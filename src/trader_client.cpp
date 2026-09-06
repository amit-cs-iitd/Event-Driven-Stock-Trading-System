// trader_client.cpp

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <iostream>
#include <string>

int main() {
  // setup
  int sock = socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in serv_addr{};  // initialization
  serv_addr.sin_family = AF_INET;
  serv_addr.sin_port = htons(9000);
  inet_pton(AF_INET, "127.0.0.1", &serv_addr.sin_addr);
  //[remove] connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr));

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

  // char buffer[1024];
  while (true) {
    poll(pfds, 2, -1);
    if (pfds[0].revents & POLLIN) {
      std::string input;
      std::getline(std::cin, input);
      send(sock, input.c_str(), input.length(), 0);
    }
    if (pfds[1].revents & POLLIN) {
      char buffer[1024] = {0};
      int bytes = read(sock, buffer, sizeof(buffer));
      if (bytes <= 0) {
        std::cout << "Server closed connection.\n";
        break;
      }
      // [remove] buffer[bytes] = '\0';
      std::cout << "Server says: " << buffer << "\n";
    }
  }
  close(sock);
  return 0;
}