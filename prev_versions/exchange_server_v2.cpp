#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <unistd.h>  // provides access to the POSIX api

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

using Quantity = unsigned int;
using Price = unsigned int;
using OrderId = unsigned int;

enum class Instrument { JNST, IMCT };
enum class OrderType { BUY, SELL };
enum class ClientRole { UNKNOWN, TRADER, MARKET_DATA };

struct Order {
  OrderId id;
  unsigned long long owner;
  Instrument instrument;
  Quantity remaining;
  Price price;
  OrderType type;
};

struct Execution {
  unsigned long long owner;
  OrderType type;
  Instrument instrument;
  Quantity quantity;
  Price price;
  bool notifyMarket;
};

struct Client {
  unsigned long long id;
  ClientRole role = ClientRole::UNKNOWN;
  std::string username;
  std::string input;
  std::set<Instrument> subscriptions;
};

///
int server_fd = -1;
int event_queue = -1;
//

std::string InstrumentName(Instrument instrument) {
  return instrument == Instrument::JNST ? "JNST" : "IMCT";
}

bool ParseInstrument(const std::string& text, Instrument& instrument) {
  if (text == "JNST") {
    instrument = Instrument::JNST;
    return true;
  }
  if (text == "IMCT") {
    instrument = Instrument::IMCT;
    return true;
  }
  return false;
}

bool ParseNumber(const std::string& text, long long minimum, long long maximum,
                 unsigned int& value) {
  try {
    size_t position = 0;
    long long number = std::stoll(text, &position);
    if (position != text.size() || number < minimum || number > maximum)
      return false;
    value = static_cast<unsigned int>(number);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

class MatchingEngine {
 private:
  std::vector<Order> orders_;

 public:
  bool Cancel(OrderId id, unsigned long long owner) {
    auto order = std::find_if(
        orders_.begin(), orders_.end(), [id, owner](const Order& candidate) {
          return candidate.id == id && candidate.owner == owner;
        });
    if (order == orders_.end()) return false;
    orders_.erase(order);
    return true;
  }

  std::vector<Execution> Add(Order incoming) {
    std::vector<Execution> executions;
    for (auto resting = orders_.begin();
         resting != orders_.end() && incoming.remaining > 0;) {
      bool matches = resting->instrument == incoming.instrument &&
                     resting->price == incoming.price &&
                     resting->type != incoming.type;
      if (!matches) {
        ++resting;
        continue;
      }
      Quantity quantity = std::min(incoming.remaining, resting->remaining);
      incoming.remaining -= quantity;
      resting->remaining -= quantity;
      executions.push_back({incoming.owner, incoming.type, incoming.instrument,
                            quantity, incoming.price, true});
      executions.push_back({resting->owner, resting->type, resting->instrument,
                            quantity, resting->price, false});
      if (resting->remaining == 0)
        resting = orders_.erase(resting);
      else
        ++resting;
    }
    if (incoming.remaining > 0) orders_.push_back(incoming);
    return executions;
  }
};

//
bool SendLine(int fd, const std::string& message) {
  std::string line = message + "\n";
  size_t sent = 0;
  while (sent < line.size()) {
    ssize_t count = send(fd, line.data() + sent, line.size() - sent, 0);
    if (count < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    sent += static_cast<size_t>(count);
  }
  return true;
}

void RegisterRead(int fd) {
  struct kevent change;
  EV_SET(&change, fd, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, nullptr);
  if (kevent(event_queue, &change, 1, nullptr, 0, nullptr) < 0)
    perror("kevent add");
}

void RemoveRead(int fd) {
  struct kevent change;
  EV_SET(&change, fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
  kevent(event_queue, &change, 1, nullptr, 0, nullptr);
}

void handle_sigint([[maybe_unused]] int sig) {
  std::cout << "\nShutting down exchange server...\n";
  if (event_queue >= 0) close(event_queue);
  if (server_fd >= 0) close(server_fd);
  exit(0);
}

bool ParsePort(const char* text, unsigned short& port) {
  try {
    size_t position = 0;
    unsigned long value = std::stoul(text, &position);
    if (position != std::string(text).size() || value == 0 || value > 65535)
      return false;
    port = static_cast<unsigned short>(value);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

int main(int argc, char* argv[]) {
  if (argc != 3) {
    std::cerr << "Usage: " << argv[0] << " <ip> <port>\n";
    return 1;
  }
  unsigned short port;
  in_addr bindAddress{};
  if (!ParsePort(argv[2], port) ||
      inet_pton(AF_INET, argv[1], &bindAddress) != 1) {
    std::cerr << "Invalid IPv4 address or port.\n";
    return 1;
  }

  signal(SIGINT, handle_sigint);
  signal(SIGPIPE, SIG_IGN);
  server_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0) {
    perror("socket");
    return 1;
  }
  int opt = 1;
  setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr = bindAddress;
  address.sin_port = htons(port);
  if (bind(server_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) <
          0 ||
      listen(server_fd, SOMAXCONN) < 0) {
    perror("bind/listen");
    close(server_fd);
    return 1;
  }

  event_queue = kqueue();
  if (event_queue < 0) {
    perror("kqueue");
    close(server_fd);
    return 1;
  }
  RegisterRead(server_fd);
  std::cout << "Exchange Server v2 listening on " << argv[1] << ":" << port
            << " ...\n";

  std::unordered_map<int, Client> clients;
  MatchingEngine engine;
  OrderId nextOrderId = 0;
  unsigned long long nextClientId = 0;
  struct kevent events[64];

  auto disconnect = [&](int fd) {
    RemoveRead(fd);
    close(fd);
    clients.erase(fd);
    std::cout << "Client disconnected.\n";
  };

  while (true) {
    int eventCount = kevent(event_queue, nullptr, 0, events, 64, nullptr);
    if (eventCount < 0) {
      if (errno == EINTR) continue;
      perror("kevent wait");
      break;
    }
    for (int index = 0; index < eventCount; ++index) {
      int fd = static_cast<int>(events[index].ident);
      if (events[index].flags & EV_ERROR) {
        if (fd != server_fd) disconnect(fd);
        continue;
      }
      if (fd == server_fd) {
        int clientFd = accept(server_fd, nullptr, nullptr);
        if (clientFd >= 0) {
          Client newClient;
          newClient.id = nextClientId++;
          clients.emplace(clientFd, std::move(newClient));
          RegisterRead(clientFd);
          std::cout << "New Client Connected.\n";
        }
        continue;
      }
      if (!clients.count(fd)) continue;
      char buffer[4096];
      ssize_t bytes = read(fd, buffer, sizeof(buffer));
      if (bytes <= 0) {
        disconnect(fd);
        continue;
      }
      Client& client = clients.at(fd);
      client.input.append(buffer, static_cast<size_t>(bytes));
      size_t newline;
      while ((newline = client.input.find('\n')) != std::string::npos) {
        std::string message = client.input.substr(0, newline);
        client.input.erase(0, newline + 1);
        if (!message.empty() && message.back() == '\r') message.pop_back();
        std::istringstream request(message);
        std::string command;
        request >> command;
        bool quit = false;

        if (command == "QUIT") {
          SendLine(fd, "OK");
          quit = true;
        } else if (command == "LOGIN") {
          std::string username, extra;
          request >> username >> extra;
          bool used = false;
          for (const auto& entry : clients)
            used |= entry.second.username == username;
          if (client.role != ClientRole::UNKNOWN || username.empty() ||
              !extra.empty() || used)
            SendLine(fd, "ERROR invalid or duplicate LOGIN");
          else {
            client.role = ClientRole::TRADER;
            client.username = username;
            SendLine(fd, "OK");
          }
        } else if (command == "SUBSCRIBE" || command == "UNSUBSCRIBE") {
          std::string instrumentText, extra;
          Instrument instrument;
          request >> instrumentText >> extra;
          if (client.role == ClientRole::TRADER)
            SendLine(fd, "ERROR command not permitted");
          else if (!ParseInstrument(instrumentText, instrument) ||
                   !extra.empty())
            SendLine(fd, "ERROR invalid instrument");
          else {
            client.role = ClientRole::MARKET_DATA;
            if (command == "SUBSCRIBE")
              client.subscriptions.insert(instrument);
            else
              client.subscriptions.erase(instrument);
            SendLine(fd, "OK");
          }
        } else if (command == "BUY" || command == "SELL") {
          std::string instrumentText, quantityText, priceText, extra;
          Instrument instrument;
          unsigned int quantity, price;
          request >> instrumentText >> quantityText >> priceText >> extra;
          if (client.role != ClientRole::TRADER)
            SendLine(fd, "ERROR LOGIN as a trader first");
          else if (!ParseInstrument(instrumentText, instrument) ||
                   !ParseNumber(quantityText, 1,
                                std::numeric_limits<int>::max(), quantity) ||
                   !ParseNumber(priceText, 1, std::numeric_limits<int>::max(),
                                price) ||
                   !extra.empty())
            SendLine(fd, "ERROR invalid order");
          else {
            Order order{nextOrderId++,
                        client.id,
                        instrument,
                        quantity,
                        price,
                        command == "BUY" ? OrderType::BUY : OrderType::SELL};
            SendLine(fd, "ORDER_ACCEPTED " + std::to_string(order.id));
            for (const Execution& execution : engine.Add(order)) {
              std::string side =
                  execution.type == OrderType::BUY ? "BOUGHT" : "SOLD";
              for (const auto& entry : clients) {
                if (entry.second.id != execution.owner) continue;
                SendLine(entry.first,
                         side + " " + InstrumentName(execution.instrument) +
                             " " + std::to_string(execution.quantity) + " " +
                             std::to_string(execution.price));
                break;
              }
              if (execution.notifyMarket)
                for (const auto& entry : clients)
                  if (entry.second.role == ClientRole::MARKET_DATA &&
                      entry.second.subscriptions.count(execution.instrument))
                    SendLine(entry.first,
                             "TRADE " + InstrumentName(execution.instrument) +
                                 " " + std::to_string(execution.quantity) +
                                 " " + std::to_string(execution.price));
            }
          }
        } else if (command == "CANCEL") {
          std::string orderText, extra;
          unsigned int orderId;
          request >> orderText >> extra;
          if (client.role != ClientRole::TRADER ||
              !ParseNumber(orderText, 0, std::numeric_limits<int>::max(),
                           orderId) ||
              !extra.empty() || !engine.Cancel(orderId, client.id))
            SendLine(fd, "ERROR cannot cancel order");
          else
            SendLine(fd, "ORDER_CANCELLED " + std::to_string(orderId));
        } else {
          SendLine(fd, "ERROR unknown or malformed command");
        }
        if (quit) {
          disconnect(fd);
          break;
        }
        if (!clients.count(fd)) break;
      }
    }
  }
  close(event_queue);
  close(server_fd);
  return 0;
}
