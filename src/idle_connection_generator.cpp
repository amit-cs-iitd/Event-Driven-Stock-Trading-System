#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

volatile sig_atomic_t stopRequested = 0;

void HandleSignal([[maybe_unused]] int signalNumber) { stopRequested = 1; }

bool ParseUnsigned(const char* text, unsigned long& value) {
  try {
    std::size_t position = 0;
    value = std::stoul(text, &position);
    return position == std::string(text).size();
  } catch (const std::exception&) {
    return false;
  }
}

bool SetNonBlocking(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  if (argc != 4) {
    std::cerr << "Usage: " << argv[0]
              << " <server_ip> <port> <connection_count>\n";
    return 1;
  }

  unsigned long portNumber;
  unsigned long requestedConnections;
  if (!ParseUnsigned(argv[2], portNumber) || portNumber == 0 ||
      portNumber > 65535 || !ParseUnsigned(argv[3], requestedConnections) ||
      requestedConnections == 0) {
    std::cerr << "Invalid port or connection count.\n";
    return 1;
  }

  in_addr serverAddress{};
  if (inet_pton(AF_INET, argv[1], &serverAddress) != 1) {
    std::cerr << "Invalid IPv4 address.\n";
    return 1;
  }

  signal(SIGINT, HandleSignal);
  signal(SIGTERM, HandleSignal);
  signal(SIGPIPE, SIG_IGN);

  int eventQueue = kqueue();
  if (eventQueue < 0) {
    perror("kqueue");
    return 1;
  }

  std::vector<int> sockets;
  sockets.reserve(requestedConnections);
  std::vector<int> pending;
  pending.reserve(requestedConnections);

  sockaddr_in server{};
  server.sin_family = AF_INET;
  server.sin_port = htons(static_cast<unsigned short>(portNumber));
  server.sin_addr = serverAddress;

  unsigned long completed = 0;
  unsigned long failed = 0;
  for (unsigned long index = 0; index < requestedConnections && !stopRequested;
       ++index) {
    int socketFd = socket(AF_INET, SOCK_STREAM, 0);
    if (socketFd < 0 || !SetNonBlocking(socketFd)) {
      ++failed;
      if (socketFd >= 0) close(socketFd);
      continue;
    }

    int result =
        connect(socketFd, reinterpret_cast<sockaddr*>(&server), sizeof(server));
    if (result == 0) {
      sockets.push_back(socketFd);
      ++completed;
      continue;
    }
    if (errno != EINPROGRESS) {
      ++failed;
      close(socketFd);
      continue;
    }

    struct kevent change;
    EV_SET(&change, socketFd, EVFILT_WRITE, EV_ADD | EV_ONESHOT, 0, 0, nullptr);
    if (kevent(eventQueue, &change, 1, nullptr, 0, nullptr) < 0) {
      ++failed;
      close(socketFd);
      continue;
    }
    pending.push_back(socketFd);

    struct kevent events[128];
    int eventCount = kevent(eventQueue, nullptr, 0, events, 128, nullptr);
    if (eventCount < 0 && errno != EINTR) {
      perror("kevent");
      stopRequested = 1;
      break;
    }
    for (int eventIndex = 0; eventIndex < eventCount; ++eventIndex) {
      int readyFd = static_cast<int>(events[eventIndex].ident);
      int error = 0;
      socklen_t errorLength = sizeof(error);
      getsockopt(readyFd, SOL_SOCKET, SO_ERROR, &error, &errorLength);
      if (error == 0 && !(events[eventIndex].flags & EV_ERROR)) {
        sockets.push_back(readyFd);
        ++completed;
      } else {
        close(readyFd);
        ++failed;
      }
      for (auto iterator = pending.begin(); iterator != pending.end();
           ++iterator) {
        if (*iterator == readyFd) {
          pending.erase(iterator);
          break;
        }
      }
    }
  }

  for (int socketFd : pending) {
    close(socketFd);
    ++failed;
  }
  pending.clear();

  std::cout << "Established idle connections: " << completed << "\n"
            << "Failed connections: " << failed << "\n"
            << "Press Ctrl-C to close them.\n"
            << std::flush;

  while (!stopRequested) pause();

  for (int socketFd : sockets) close(socketFd);
  close(eventQueue);
  std::cout << "Closed idle connections.\n";
  return completed == requestedConnections ? 0 : 2;
}
