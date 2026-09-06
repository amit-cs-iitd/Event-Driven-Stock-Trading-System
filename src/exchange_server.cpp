// exchange_server.cpp
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <csignal>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

using Quantity = unsigned int;
using Price = unsigned int;
using OrderId = unsigned int;

enum class Instrument { JNST, IMCT };
enum class TraderClientAction { LOGIN, BUY, SELL, CANCEL, QUIT };
enum class MarketDataClientAction { SUBSCRIBE, UNSUBSCRIBE, QUIT };
enum class ServerMessage {
  OK,
  ERROR,
  ORDER_ACCEPTED,
  ORDER_CANCELLED,
  BOUGHT,
  SOLD,
  TRADE
};

class Order {
 private:
  OrderId orderId;
  Instrument instrument;
  Quantity initialQuantity;
  Quantity remainingQuantity;
  Price price;

 public:
  Order(OrderId orderId, Instrument instrument, Quantity quantity, Price price)
      : orderId{orderId},
        instrument{instrument},
        initialQuantity{quantity},
        remainingQuantity{quantity},
        price{price} {}
  OrderId GetOrderId() { return orderId; }
  Instrument GetInstrument() { return instrument; }
  Quantity GetInitialQuantity() { return initialQuantity; }
  Quantity GetRemainingQuantity() { return remainingQuantity; }
  Price GetPrice() { return price; }
};

class MatchingEngine {
  unordered_map < Price,
  // doing this rn
};

int server_fd;
void handle_sigint([[__maybe_unused__]] int sig) {
  std::cout << "\nShutting down exchange server...\n";
  close(server_fd);
  exit(0);
}
int main() {
  signal(SIGINT, handle_sigint);
  server_fd = socket(AF_INET, SOCK_STREAM, 0);
  int opt = 1;
  setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  // set the IP to accept anything to make remote testing easier
  address.sin_addr.s_addr = INADDR_ANY;
  address.sin_port = htons(9000);  // standardize port's byte order
  // associate port 9000 with server_fd
  bind(server_fd, (struct sockaddr*)&address, sizeof(address));
  listen(server_fd, 5);
  std::cout << "Exchange Server listening on port 9000 ...\n";

  /*
  struct pollfd {
    int   fd;       // file descriptor to monitor
    short events;   // events YOU want to monitor
    short revents;  // events that ACTUALLY happened
    };
  */
  std::vector<pollfd> fds;
  fds.push_back({server_fd, POLLIN, 0});

  while (true) {
    poll(fds.data(), fds.size(), -1);
    for (size_t i = 0; i < fds.size(); ++i) {
      if (fds[i].revents & POLLIN) {
        // new client is attempting handshake
        if (fds[i].fd == server_fd) {
          int client_fd = accept(server_fd, nullptr, nullptr);
          fds.push_back({client_fd, POLLIN, 0});
          std::cout << "New Client Connected.\n";
        } else {
          // existing client is sending a message so read() it
          char buffer[1024] = {0};
          int bytes = read(fds[i].fd, buffer, sizeof(buffer));
          if (bytes <= 0) {
            close(fds[i].fd);
            fds.erase(fds.begin() + i);
            i--;
            std::cout << "Client disconnected.\n";
          } else {
            std::cout << "Client says: " << buffer << "\n";
            std::string ack = "Exchange ACK: " + std::string(buffer);
            send(fds[i].fd, ack.c_str(), ack.length(), 0);
          }
        }
      }
    }
  }
  return 0;
}