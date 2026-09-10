#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <iostream>
#include <sstream>
#include <string>

#include "includes/port.h"

namespace {

bool SendAll(int fd, const std::string& message) {
  std::size_t sent = 0;
  while (sent < message.size()) {
    ssize_t count = send(fd, message.data() + sent, message.size() - sent, 0);
    if (count < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (count == 0) return false;
    sent += static_cast<std::size_t>(count);
  }
  return true;
}

bool IsAllowedCommand(const std::string& line) {
  std::istringstream input(line);
  std::string command;
  std::string instrument;
  std::string extra;
  input >> command >> instrument;
  if (command == "QUIT") return instrument.empty() && !(input >> extra);
  if (command != "SUBSCRIBE" && command != "UNSUBSCRIBE") return false;
  return (instrument == "JNST" || instrument == "IMCT") && !(input >> extra);
}

}  // namespace

int main(int argc, char* argv[]) {
  const char* ip_arg;
  const char* port_arg;
  if (argc == 1) {
    ip_arg = "127.0.0.1";
    port_arg = "8080";
  } else if (argc == 3) {
    ip_arg = argv[1];
    port_arg = argv[2];
  } else {
    std::cerr << "Usage: " << argv[0] << " <server_ip> <port>\n";
    return 1;
  }
  Port port;
  in_addr serverAddress{};
  if (!ParsePort(port_arg, port) ||
      inet_pton(AF_INET, ip_arg, &serverAddress) != 1) {
    std::cerr << "Invalid IPv4 address or port.\n";
    return 1;
  }

  int socketFd = socket(AF_INET, SOCK_STREAM, 0);
  if (socketFd < 0) {
    perror("socket");
    return 1;
  }
  sockaddr_in server{};
  server.sin_family = AF_INET;
  server.sin_port = htons(port);
  server.sin_addr = serverAddress;
  if (connect(socketFd, reinterpret_cast<sockaddr*>(&server), sizeof(server)) <
      0) {
    perror("connect");
    close(socketFd);
    return 1;
  }

  pollfd descriptors[2]{{STDIN_FILENO, POLLIN, 0}, {socketFd, POLLIN, 0}};
  std::string incoming;
  while (true) {
    if (poll(descriptors, 2, -1) < 0) {
      if (errno == EINTR) continue;
      perror("poll");
      break;
    }
    if (descriptors[0].revents & POLLIN) {
      std::string line;
      if (!std::getline(std::cin, line)) {
        shutdown(socketFd, SHUT_WR);
        descriptors[0].fd = -1;
        descriptors[0].events = 0;
      } else {
        if (!IsAllowedCommand(line)) {
          std::cerr
              << "Allowed commands: SUBSCRIBE <instrument>, UNSUBSCRIBE "
                 "<instrument>, QUIT. {IMCT, JNST} are valid instruments.\n";
          continue;
        }
        line += '\n';
        if (!SendAll(socketFd, line)) break;
      }
    }
    if (descriptors[1].revents & (POLLIN | POLLHUP | POLLERR)) {
      char buffer[4096];
      ssize_t bytes = read(socketFd, buffer, sizeof(buffer));
      if (bytes <= 0) break;
      incoming.append(buffer, static_cast<std::size_t>(bytes));
      std::size_t newline;
      while ((newline = incoming.find('\n')) != std::string::npos) {
        std::cout << "Server says: " << incoming.substr(0, newline) << '\n';
        incoming.erase(0, newline + 1);
      }
    }
  }
  close(socketFd);
  return 0;
}
