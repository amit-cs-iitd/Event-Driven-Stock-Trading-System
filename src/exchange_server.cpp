#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <iostream>

int main() {
  int server_fd = socket(AF_INET, SOCK_STREAM, 0);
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
  int client_fd = accept(server_fd, nullptr, nullptr);
  std::cout << "Client connected.\n";
  close(client_fd);
  close(server_fd);
  return 0;
}