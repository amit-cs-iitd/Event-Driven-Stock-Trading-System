#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

volatile sig_atomic_t stopRequested = 0;

void HandleSignal([[maybe_unused]] int signalNumber) { stopRequested = 1; }

bool ParseUnsigned(const char* text, unsigned long& value) {
  if (text == nullptr || text[0] == '-' || text[0] == '\0') return false;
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

bool RegisterConnect(int eventQueue, int socketFd) {
  struct kevent change;
  EV_SET(&change, socketFd, EVFILT_WRITE, EV_ADD | EV_ONESHOT, 0, 0, nullptr);
  return kevent(eventQueue, &change, 1, nullptr, 0, nullptr) == 0;
}

void ProcessCompletedConnections(int eventQueue,
                                 std::unordered_set<int>& pending,
                                 std::vector<int>& connected,
                                 unsigned long& completed,
                                 unsigned long& failed,
                                 const timespec& timeout) {
  struct kevent events[512];
  int eventCount = kevent(eventQueue, nullptr, 0, events, 512, &timeout);
  if (eventCount < 0) {
    if (errno == EINTR) return;
    perror("kevent");
    stopRequested = 1;
    return;
  }

  for (int index = 0; index < eventCount; ++index) {
    int socketFd = static_cast<int>(events[index].ident);
    if (pending.erase(socketFd) == 0) continue;

    int socketError = 0;
    socklen_t errorLength = sizeof(socketError);
    bool valid = getsockopt(socketFd, SOL_SOCKET, SO_ERROR, &socketError,
                            &errorLength) == 0 &&
                 socketError == 0 &&
                 !(events[index].flags & (EV_ERROR | EV_EOF));
    if (valid) {
      connected.push_back(socketFd);
      ++completed;
    } else {
      close(socketFd);
      ++failed;
    }
  }
}

}  // namespace

int main(int argc, char* argv[]) {
  if (argc < 4) {
    std::cerr << "Usage: " << argv[0]
              << " <server_ip> <port> <connection_count> [source_ip ...]\n";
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
    std::cerr << "Invalid server IPv4 address.\n";
    return 1;
  }

  std::vector<in_addr> sourceAddresses;
  for (int argument = 4; argument < argc; ++argument) {
    in_addr sourceAddress{};
    if (inet_pton(AF_INET, argv[argument], &sourceAddress) != 1) {
      std::cerr << "Invalid source IPv4 address: " << argv[argument] << "\n";
      return 1;
    }
    sourceAddresses.push_back(sourceAddress);
  }

  signal(SIGINT, HandleSignal);
  signal(SIGTERM, HandleSignal);

  int eventQueue = kqueue();
  if (eventQueue < 0) {
    perror("kqueue");
    return 1;
  }

  std::vector<int> connected;
  connected.reserve(requestedConnections);
  std::unordered_set<int> pending;

  sockaddr_in server{};
  server.sin_family = AF_INET;
  server.sin_port = htons(static_cast<unsigned short>(portNumber));
  server.sin_addr = serverAddress;

  unsigned long completed = 0;
  unsigned long failed = 0;
  unsigned long attempted = 0;
  constexpr std::size_t BatchSize = 1024;

  while (attempted < requestedConnections && !stopRequested) {
    std::size_t batchCount = 0;
    while (attempted < requestedConnections && batchCount < BatchSize &&
           !stopRequested) {
      int socketFd = socket(AF_INET, SOCK_STREAM, 0);
      ++attempted;
      ++batchCount;
      if (socketFd < 0 || !SetNonBlocking(socketFd)) {
        ++failed;
        if (socketFd >= 0) close(socketFd);
        continue;
      }

      if (!sourceAddresses.empty()) {
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_addr =
            sourceAddresses[(attempted - 1) % sourceAddresses.size()];
        local.sin_port = htons(0);
        if (bind(socketFd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) <
            0) {
          ++failed;
          close(socketFd);
          continue;
        }
      }

      int result = connect(socketFd, reinterpret_cast<sockaddr*>(&server),
                           sizeof(server));
      if (result == 0) {
        connected.push_back(socketFd);
        ++completed;
        continue;
      }
      if (errno != EINPROGRESS || !RegisterConnect(eventQueue, socketFd)) {
        ++failed;
        close(socketFd);
        continue;
      }
      pending.insert(socketFd);
    }

    timespec timeout{0, 0};
    ProcessCompletedConnections(eventQueue, pending, connected, completed,
                                failed, timeout);
  }

  while (!pending.empty() && !stopRequested) {
    timespec timeout{0, 100000000};
    ProcessCompletedConnections(eventQueue, pending, connected, completed,
                                failed, timeout);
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

  for (int socketFd : connected) close(socketFd);
  close(eventQueue);
  std::cout << "Closed idle connections.\n";
  return completed == requestedConnections ? 0 : 2;
}
