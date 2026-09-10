#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "includes/command_parser.h"
#include "includes/matching_engine.h"
#include "includes/port.h"

namespace {

int serverFd = -1;
int eventQueue = -1;

struct ConnectedClient {
  ClientId id;
  ClientRole role{ClientRole::UNKNOWN};
  std::string username;
  std::string input;
  std::deque<std::string> output;
  std::set<Instrument> subscriptions;
  bool closing{false};
};

std::string InstrumentName(Instrument instrument) {
  return instrument == Instrument::JNST ? "JNST" : "IMCT";
}

bool SetNonBlocking(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

void RegisterRead(int fd) {
  struct kevent change;
  EV_SET(&change, fd, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, nullptr);
  if (kevent(eventQueue, &change, 1, nullptr, 0, nullptr) < 0)
    perror("kevent add");
}

void RemoveRead(int fd) {
  struct kevent change;
  EV_SET(&change, fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
  if (kevent(eventQueue, &change, 1, nullptr, 0, nullptr) < 0 &&
      errno != ENOENT && errno != EBADF)
    perror("kevent remove");
}

void RegisterWrite(int fd) {
  struct kevent change;
  EV_SET(&change, fd, EVFILT_WRITE, EV_ADD | EV_ENABLE, 0, 0, nullptr);
  if (kevent(eventQueue, &change, 1, nullptr, 0, nullptr) < 0)
    perror("kevent add write");
}

void RemoveWrite(int fd) {
  struct kevent change;
  EV_SET(&change, fd, EVFILT_WRITE, EV_DELETE, 0, 0, nullptr);
  if (kevent(eventQueue, &change, 1, nullptr, 0, nullptr) < 0 &&
      errno != ENOENT && errno != EBADF)
    perror("kevent remove write");
}

void QueueLine(int fd, const std::string& message,
               std::unordered_map<int, ConnectedClient>& clients) {
  auto client = clients.find(fd);
  if (client == clients.end()) return;
  client->second.output.push_back(message + "\n");
  RegisterWrite(fd);
}

bool FlushClient(ConnectedClient& client, int fd) {
  while (!client.output.empty()) {
    std::string& line = client.output.front();
    ssize_t count = send(fd, line.data(), line.size(), 0);
    if (count < 0) {
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) return true;
      return false;
    }
    if (count == 0) return false;
    line.erase(0, static_cast<std::size_t>(count));
    if (line.empty()) client.output.pop_front();
  }
  RemoveWrite(fd);
  return true;
}

void HandleInterrupt([[maybe_unused]] int signalNumber) {
  constexpr char shutdownMessage[] = "\nShutting down exchange server...\n";
  write(STDOUT_FILENO, shutdownMessage, sizeof(shutdownMessage) - 1);
  if (eventQueue >= 0) close(eventQueue);
  if (serverFd >= 0) close(serverFd);
  std::_Exit(0);
}

void NotifyExecutions(const std::vector<Execution>& executions,
                      std::unordered_map<int, ConnectedClient>& clients) {
  for (const Execution& execution : executions) {
    for (const auto& entry : clients) {
      if (entry.second.id != execution.ownerId_) continue;
      const std::string side = execution.side_ == Side::BUY ? "BOUGHT" : "SOLD";
      QueueLine(entry.first,
                side + " " + InstrumentName(execution.instrument_) + " " +
                    std::to_string(execution.quantity_) + " " +
                    std::to_string(execution.price_),
                clients);
      break;
    }

    if (!execution.notifyMarket_) continue;
    for (const auto& entry : clients) {
      const ConnectedClient& client = entry.second;
      if (client.role == ClientRole::MARKET_DATA &&
          client.subscriptions.find(execution.instrument_) !=
              client.subscriptions.end()) {
        QueueLine(entry.first,
                  "TRADE " + InstrumentName(execution.instrument_) + " " +
                      std::to_string(execution.quantity_) + " " +
                      std::to_string(execution.price_),
                  clients);
      }
    }
  }
}

bool ExecuteCommand(int fd, const Command& command, ConnectedClient& client,
                    std::unordered_map<int, ConnectedClient>& clients,
                    MatchingEngine& engine, OrderId& nextOrderId) {
  if (command.type == CommandType::INVALID) {
    QueueLine(fd, "ERROR " + command.error, clients);
  } else if (command.type == CommandType::QUIT) {
    QueueLine(fd, "OK", clients);
    client.closing = true;
    RemoveRead(fd);
  } else if (command.type == CommandType::LOGIN) {
    bool usernameInUse = false;
    for (const auto& entry : clients)
      usernameInUse |= entry.second.username == command.username;
    if (client.role != ClientRole::UNKNOWN || usernameInUse)
      QueueLine(fd, "ERROR invalid or duplicate LOGIN", clients);
    else {
      client.role = ClientRole::TRADER;
      client.username = command.username;
      QueueLine(fd, "OK", clients);
    }
  } else if (command.type == CommandType::SUBSCRIBE ||
             command.type == CommandType::UNSUBSCRIBE) {
    if (client.role == ClientRole::TRADER) {
      QueueLine(fd, "ERROR command not permitted", clients);
    } else {
      client.role = ClientRole::MARKET_DATA;
      if (command.type == CommandType::SUBSCRIBE)
        client.subscriptions.insert(command.instrument);
      else
        client.subscriptions.erase(command.instrument);
      QueueLine(fd, "OK", clients);
    }
  } else if (command.type == CommandType::BUY ||
             command.type == CommandType::SELL) {
    if (client.role != ClientRole::TRADER) {
      QueueLine(fd, "ERROR LOGIN as a trader first", clients);
    } else if (nextOrderId > static_cast<OrderId>(INT_MAX)) {
      QueueLine(fd, "ERROR order id limit reached", clients);
    } else {
      Side side = command.type == CommandType::BUY ? Side::BUY : Side::SELL;
      auto order =
          std::make_shared<Order>(nextOrderId++, command.instrument, client.id,
                                  side, command.price, command.quantity);
      QueueLine(fd, "ORDER_ACCEPTED " + std::to_string(order->GetOrderId()),
                clients);
      NotifyExecutions(engine.AddOrder(std::move(order)), clients);
    }
  } else if (command.type == CommandType::CANCEL) {
    if (client.role != ClientRole::TRADER ||
        !engine.CancelOrder(command.orderId, client.id))
      QueueLine(fd, "ERROR cannot cancel order", clients);
    else
      QueueLine(fd, "ORDER_CANCELLED " + std::to_string(command.orderId),
                clients);
  }
  return true;
}

}  // namespace

int main(int argc, char* argv[]) {
  const char* ip_arg;
  const char* port_arg;
  if (argc == 1) {
    ip_arg = "127.0.0.1";
    port_arg = "5000";
  } else if (argc == 3) {
    ip_arg = argv[1];
    port_arg = argv[2];
  } else {
    std::cerr << "Usage: " << argv[0] << " <ip> <port>\n";
    return 1;
  }

  Port port;
  in_addr bindAddress{};
  if (!ParsePort(port_arg, port) ||
      inet_pton(AF_INET, ip_arg, &bindAddress) != 1) {
    std::cerr << "Invalid IPv4 address or port.\n";
    return 1;
  }

  signal(SIGINT, HandleInterrupt);
  signal(SIGPIPE, SIG_IGN);

  serverFd = socket(AF_INET, SOCK_STREAM, 0);
  if (serverFd < 0) {
    perror("socket");
    return 1;
  }

  int reuseAddress = 1;
  setsockopt(serverFd, SOL_SOCKET, SO_REUSEADDR, &reuseAddress,
             sizeof(reuseAddress));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr = bindAddress;
  address.sin_port = htons(port);
  if (bind(serverFd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) <
          0 ||
      listen(serverFd, SOMAXCONN) < 0) {
    perror("bind/listen");
    close(serverFd);
    return 1;
  }

  eventQueue = kqueue();
  if (eventQueue < 0) {
    perror("kqueue");
    close(serverFd);
    return 1;
  }
  RegisterRead(serverFd);
  std::cout << "Exchange Server listening on " << ip_arg << ":" << port
            << " ...\n";

  std::unordered_map<int, ConnectedClient> clients;
  MatchingEngine engine;
  ClientId nextClientId = 0;
  OrderId nextOrderId = 0;
  struct kevent events[64];

  auto disconnect = [&](int fd) {
    RemoveRead(fd);
    RemoveWrite(fd);
    close(fd);
    clients.erase(fd);
  };

  while (true) {
    int eventCount = kevent(eventQueue, nullptr, 0, events, 64, nullptr);
    if (eventCount < 0) {
      if (errno == EINTR) continue;
      perror("kevent wait");
      break;
    }

    for (int index = 0; index < eventCount; ++index) {
      int fd = static_cast<int>(events[index].ident);
      if (events[index].flags & EV_ERROR) {
        if (fd != serverFd) disconnect(fd);
        continue;
      }
      if (fd == serverFd) {
        int clientFd = accept(serverFd, nullptr, nullptr);
        if (clientFd >= 0) {
          if (!SetNonBlocking(clientFd)) {
            close(clientFd);
            continue;
          }
          clients.emplace(
              clientFd,
              ConnectedClient{
                  nextClientId++, ClientRole::UNKNOWN, {}, {}, {}, {}, false});
          RegisterRead(clientFd);
        }
        continue;
      }
      if (clients.find(fd) == clients.end()) continue;

      if (events[index].filter == EVFILT_WRITE) {
        ConnectedClient& client = clients.at(fd);
        if (!FlushClient(client, fd)) {
          disconnect(fd);
        } else if (client.closing && client.output.empty()) {
          disconnect(fd);
        }
        continue;
      }

      char buffer[4096];
      ssize_t bytes = read(fd, buffer, sizeof(buffer));
      if (bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
      if (bytes <= 0) {
        disconnect(fd);
        continue;
      }

      clients.at(fd).input.append(buffer, static_cast<std::size_t>(bytes));
      while (clients.find(fd) != clients.end()) {
        ConnectedClient& client = clients.at(fd);
        std::size_t newline = client.input.find('\n');
        if (newline == std::string::npos) break;
        std::string line = client.input.substr(0, newline);
        client.input.erase(0, newline + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        Command command = ParseCommand(line);
        bool keepConnection =
            ExecuteCommand(fd, command, client, clients, engine, nextOrderId);
        if (!keepConnection) {
          disconnect(fd);
          break;
        }
        if (client.closing) break;
      }
    }
  }

  close(eventQueue);
  close(serverFd);
  return 0;
}
