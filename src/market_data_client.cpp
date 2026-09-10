#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <deque>
#include <iostream>
#include <sstream>
#include <string>

#include "includes/port.h"

namespace {

bool SetNonBlocking(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool FlushOutput(int fd, std::deque<std::string>& output) {
  while (!output.empty()) {
    std::string& message = output.front();
    ssize_t count = send(fd, message.data(), message.size(), 0);
    if (count < 0) {
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) return true;
      return false;
    }
    if (count == 0) return false;
    message.erase(0, static_cast<std::size_t>(count));
    if (message.empty()) output.pop_front();
  }
  return true;
}

bool ValidateCommand(const std::string& line, std::string& error) {
  std::istringstream input(line);
  std::string command;
  std::string instrument;
  std::string extra;
  input >> command >> instrument;
  if (command == "QUIT") {
    if (instrument.empty() && !(input >> extra)) return true;
    error = "QUIT does not take arguments";
    return false;
  }
  if (command != "SUBSCRIBE" && command != "UNSUBSCRIBE") {
    error = command.empty()
                ? "command cannot be empty"
                : "command not permitted for market-data client: " + command;
    return false;
  }
  if (instrument != "JNST" && instrument != "IMCT") {
    error = "instrument must be JNST or IMCT";
    return false;
  }
  if (input >> extra) {
    error = command + " takes exactly one instrument";
    return false;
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
  if (!SetNonBlocking(socketFd)) {
    perror("fcntl");
    close(socketFd);
    return 1;
  }

  std::deque<std::string> output;
  pollfd descriptors[2]{{STDIN_FILENO, POLLIN, 0}, {socketFd, POLLIN, 0}};
  std::string incoming;
  while (true) {
    descriptors[1].events = POLLIN | (output.empty() ? 0 : POLLOUT);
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
        std::string error;
        if (!ValidateCommand(line, error)) {
          std::cerr
              << "ERROR " << error
              << ". Allowed commands: SUBSCRIBE <instrument>, UNSUBSCRIBE "
                 "<instrument>, QUIT.\n";
          continue;
        }
        output.push_back(line + '\n');
      }
    }
    if (descriptors[1].revents & POLLOUT && !FlushOutput(socketFd, output))
      break;
    if (descriptors[1].revents & (POLLIN | POLLHUP | POLLERR)) {
      char buffer[4096];
      ssize_t bytes = read(socketFd, buffer, sizeof(buffer));
      if (bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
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
