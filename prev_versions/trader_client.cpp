// trader_client.cpp

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <iostream>
#include <limits>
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

  // setup
  int sock = socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in serv_addr{};  // initialization
  serv_addr.sin_family = AF_INET;
  serv_addr.sin_port = htons(port);
  serv_addr.sin_addr = serverAddress;
  // verify
  if (connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) < 0) {
    std::cerr << "Connection Failed.\n";
    return 1;
  }

  // io multiplexing
  pollfd pfds[2];
  pfds[0].fd = STDIN_FILENO;
  pfds[0].events = POLLIN;
  pfds[1].fd = sock;
  pfds[1].events = POLLIN;

  std::string incoming;
  while (true) {
    if (poll(pfds, 2, -1) < 0) {
      perror("poll");
      break;
    }
    if (pfds[0].revents & POLLIN) {
      std::string input;
      if (!std::getline(std::cin, input)) {
        shutdown(sock, SHUT_WR);
        pfds[0].fd = -1;
        pfds[0].events = 0;
      } else {
        input += '\n';
        if (send(sock, input.c_str(), input.length(), 0) < 0) {
          std::cerr << "Failed to send request.\n";
          break;
        }
      }
    }
    if (pfds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
      char buffer[4096];
      ssize_t bytes = read(sock, buffer, sizeof(buffer));
      if (bytes <= 0) {
        std::cout << "Server closed connection.\n";
        break;
      }
      incoming.append(buffer, static_cast<size_t>(bytes));
      size_t newline;
      while ((newline = incoming.find('\n')) != std::string::npos) {
        std::string response = incoming.substr(0, newline);
        incoming.erase(0, newline + 1);
        if (!response.empty() && response.back() == '\r') response.pop_back();
        std::cout << "Server says: " << response << "\n";
      }
    }
  }
  close(sock);
  return 0;
}