// market_data_client.cpp
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <iostream>
#include <string>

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
    std::cerr << "Usage: " << argv[0] << " <server_ip> <port>\n";
    return 1;
  }
  unsigned short port;
  in_addr serverAddress{};
  if (!ParsePort(argv[2], port) ||
      inet_pton(AF_INET, argv[1], &serverAddress) != 1) {
    std::cerr << "Invalid IPv4 address or port.\n";
    return 1;
  }

  int sock = socket(AF_INET, SOCK_STREAM, 0);
  if (sock < 0) {
    perror("socket");
    return 1;
  }
  sockaddr_in server{};
  server.sin_family = AF_INET;
  server.sin_port = htons(port);
  server.sin_addr = serverAddress;
  if (connect(sock, reinterpret_cast<sockaddr*>(&server), sizeof(server)) < 0) {
    perror("connect");
    close(sock);
    return 1;
  }

  pollfd fds[2]{{STDIN_FILENO, POLLIN, 0}, {sock, POLLIN, 0}};
  std::string incoming;
  while (true) {
    if (poll(fds, 2, -1) < 0) {
      if (errno == EINTR) continue;
      perror("poll");
      break;
    }
    if (fds[0].revents & POLLIN) {
      std::string input;
      if (!std::getline(std::cin, input)) {
        shutdown(sock, SHUT_WR);
        fds[0].fd = -1;
        fds[0].events = 0;
      } else {
        input += '\n';
        if (send(sock, input.data(), input.size(), 0) < 0) break;
      }
    }
    if (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
      char buffer[4096];
      ssize_t bytes = read(sock, buffer, sizeof(buffer));
      if (bytes <= 0) {
        std::cout << "Server closed connection.\n";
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
  close(sock);
  return 0;
}
