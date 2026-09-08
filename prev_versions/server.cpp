// provides functions for manipulating ip addresses
// inet_pton()
#include <arpa/inet.h>
// provides internet protocol family structures and constants
// sockaddr_in, in_addr
#include <netinet/in.h>
// provides the kqueue event notification interface
// kqueue(), kevent(), macros related to it like EV_SET
#include <sys/event.h>
// provides the core api for creating and managing network endpoints
// methods like socket(), bind(), listen(), accept()
#include <sys/socket.h>
// provides access to the POSIX api
// constants like STDIN_FILENO
#include <unistd.h>

#include <string>

#include "includes/matching_engine.h"
#include "includes/port.h"

// declare globally for signal handling and convenience of helper functions

// file descriptor of the server's main listening port
// server uses this specific file descriptor to bind to a port,
// listen for traffic, accept new incoming client connections
int server_fd = -1;

// file descriptor of the kqueue instance
// central hub for event monitoring, allowing applications to add,
// remove and wait for network events
int event_queue = -1;

// the os does not guarantee that the entire payload will be transmitted
// in a single operation/function call when we call the send() function
// this wrapper/helper ensures that complete message is reliably transmitted
// before the program moves on
bool SendLine(int fd, const std::string& message) {
  std::string line = message + "\n";  // framing with delimiter
  size_t sent = 0;  // track the number of characters sent over send()
  while (sent < line.size()) {
    ssize_t count = send(fd, line.data() + sent, line.size() - sent(), 0);
    // ssize is signed, using here because send can return -1 incase of error
    // syntax is send(file_descriptor, underlying character buffer offset by
    // number of characters sent, number of character remaining to send,
    // filters(here 0 for no filter))
    // if send() returns > 0, it is the number of bytes. if = 0  then no bytes
    // sent. if < 0 then error occured.
    if (count < 0) {
      if (errno == EINTR)
        continue;  // interrupted system call. temporary failure. retry send().
      else
        return false;  // real error
    }
    sent += static_cast<size_t>(count);
  }
  return true;
}

// this function tells the kernel's event queue to monitor the specific file
// descriptor passed on as argument and notify the application only when there
// is data to be read
void RegisterRead(int fd) {
  struct kevent change;  // c-style struct syntax
  // system defined MACRO to modify the change variable defined above
  EV_SET(&change, fd, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, nullptr);
  if (kevent(event_queue, &change, 1, nullptr, 0, nullptr) < 0)
    perror("kevent add");
}

// remove the file descriptor from the event loop, in case want to stop
// receiving data from a specific socket. failing to do so can lead to a state
// where kqueue continuously triggers errors or wastes cpu cycles
void RemoveRead(int fd) {
  struct kevent change;
  EV_SET(&change, fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
  if (kevent(event_queue, &change, 1, nullptr, 0, nullptr) < 0) {
    // Suppress errors if the fd was already removed or closed elsewhere
    if (errno != ENOENT && errno != EBADF) {
      perror("kevent remove");
    }
  }
}

// handle Ctrl+C interrupt signal on the server to close it gracefully
void handle_sigint([[maybe_unused]] int sig) {
  std::cout << "\nShutting down exchange server...\n";
  if (event_queue >= 0) close(event_queue);
  if (server_fd >= 0) close(server_fd);
  exit(0);
}

// parsers & helper for writing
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

int main(int argc, char* argv[]) {
  // handle commnad line arguments
  const char* ip_arg;
  const char* port_arg;
  if (argc == 1) {
    ip_arg = "127.0.0.1";
    port_arg = "8080";
  } else if (argc == 3) {
    ip_arg = argv[1];
    port_arg = argv[2];
  } else {
    // only 1 or too many arguments
    std::cerr << "Usage: " << argv[0] << " <ip> <port>\n";
    return 1;
  }

  // setup
  Port port;
  in_addr bindAddress{};
  // verify the correctness of port and ip address provided
  if (!ParsePort(argv[2], port) ||
      inet_pton(AF_INET, argv[1], &bindAddress) != 1) {
    std::cerr << "Invalid IPv4 address or port.\n";
    return 1;
  }

  // signal handlers
  signal(SIGINT, handle_sigint);
  signal(SIGPIPE, SIG_IGN);

  // set server fd & check it
  server_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0) {
    perror("socket");
    return 1;
  }
  // configure socket options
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
  // setup kqueue
  event_queue = kqueue();
  if (event_queue < 0) {
    perror("kqueue");
    close(server_fd);
    return 1;
  }
  RegisterRead(server_fd);
  std::cout << "Exchange Server listening on " << port_arg << ":" << port
            << " ...\n";
  std::unordered_map<int, Client> clients;
  OrderId nextOrderId = 0;
  ClientId nextClientId = 0;

  // output buffer size set to 64, can hold 64 ready events per kevent() call
  // if more than 64 were ready, they can be processes in subsequent calls
  struct kevent events[64];

  auto disconnect = [&](int fd) {
    RemoveRead(fd);
    close(fd);
    clients.erase(fd);
    std::cout << "Client disconnected.\n";
  };
}