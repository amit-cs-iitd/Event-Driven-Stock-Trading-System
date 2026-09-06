// market_data_client_v2.cpp
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <iostream>
#include <string>

int main() {
  int sock = socket(AF_INET, SOCK_STREAM, 0);
  if (sock < 0) {
    perror("socket");
    return 1;
  }
  sockaddr_in server{};
  server.sin_family = AF_INET;
  server.sin_port = htons(9000);
  inet_pton(AF_INET, "127.0.0.1", &server.sin_addr);
  if (connect(sock, reinterpret_cast<sockaddr*>(&server), sizeof(server)) < 0) {
    perror("connect");
    close(sock);
    return 1;
  }

  int event_queue = kqueue();
  if (event_queue < 0) {
    perror("kqueue");
    close(sock);
    return 1;
  }
  struct kevent changes[2];
  EV_SET(&changes[0], STDIN_FILENO, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0,
         nullptr);
  EV_SET(&changes[1], sock, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, nullptr);
  if (kevent(event_queue, changes, 2, nullptr, 0, nullptr) < 0) {
    perror("kevent add");
    close(event_queue);
    close(sock);
    return 1;
  }

  std::string incoming;
  struct kevent events[2];
  while (true) {
    int eventCount = kevent(event_queue, nullptr, 0, events, 2, nullptr);
    if (eventCount < 0) {
      if (errno == EINTR) continue;
      perror("kevent wait");
      break;
    }
    bool disconnected = false;
    for (int index = 0; index < eventCount; ++index) {
      if (events[index].flags & EV_ERROR) {
        disconnected = true;
        break;
      }
      if (events[index].ident == STDIN_FILENO) {
        std::string input;
        if (!std::getline(std::cin, input)) {
          shutdown(sock, SHUT_WR);
          struct kevent change;
          EV_SET(&change, STDIN_FILENO, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
          kevent(event_queue, &change, 1, nullptr, 0, nullptr);
        } else {
          input += '\n';
          if (send(sock, input.data(), input.size(), 0) < 0)
            disconnected = true;
        }
      } else if (events[index].ident == static_cast<uintptr_t>(sock)) {
        char buffer[4096];
        ssize_t bytes = read(sock, buffer, sizeof(buffer));
        if (bytes <= 0) {
          std::cout << "Server closed connection.\n";
          disconnected = true;
          break;
        }
        incoming.append(buffer, static_cast<size_t>(bytes));
        size_t newline;
        while ((newline = incoming.find('\n')) != std::string::npos) {
          std::string message = incoming.substr(0, newline);
          incoming.erase(0, newline + 1);
          if (!message.empty() && message.back() == '\r') message.pop_back();
          std::cout << "Server says: " << message << "\n";
        }
      }
    }
    if (disconnected) break;
  }
  close(event_queue);
  close(sock);
  return 0;
}
