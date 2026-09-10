# Trading System

A small TCP-based exchange written in C++17. The system includes an exchange server, trader clients, market-data clients, and a connection generator for the scalability experiment.

The server uses the FreeBSD `kqueue` API to handle multiple connections in one event-driven process. Orders are matched independently for `JNST` and `IMCT` at exactly the same price.

## Requirements

The intended environment is the FreeBSD VM used for the assignment. The
implementation is written in C++17 and uses the FreeBSD POSIX socket API and
`kqueue()`.

You will need:

- A C++17 compiler (`clang++` or `g++`)
- CMake 3.10 or newer
- FreeBSD, because the server and connection generator use `kqueue()`

## Build

From the project root:

```sh
cmake -S . -B build
cmake --build build -j2
```

The build produces:

- `build/exchange_server`
- `build/trader_client`
- `build/market_data_client`
- `build/idle_connection_generator`

The server and clients use direct POSIX TCP sockets. No external networking library is required.

The launcher scripts are executable, use `exec`, and pass all arguments to the
corresponding compiled program. Build the project before using the launchers.

## Start the server

Using the launcher:

```sh
./server/run-server
```

This listens on `127.0.0.1:5000` by default and keeps running until interrupted.
A custom address and port can be supplied:

```sh
./server/run-server 127.0.0.1 5000
```

The equivalent direct command is:

```sh
./build/exchange_server 127.0.0.1 5000
```

Press `Ctrl-C` to shut the server down.

## Start a trader client

In another terminal:

```sh
./client/run-trader
```

Or specify the server address and port:

```sh
./client/run-trader 127.0.0.1 5000
```

The launcher accepts either no arguments or exactly two arguments:
`<server_ip> <port>`. It does not accept a username as a command-line
argument. Enter the username through the interactive protocol instead.

After connecting, enter protocol commands such as:

```text
LOGIN alice
BUY JNST 100 238
CANCEL 0
QUIT
```

A trader can submit `BUY`, `SELL`, and `CANCEL` commands after logging in. The client prints server responses and execution notifications as they arrive.

## Start a market-data client

In another terminal:

```sh
./client/run-market-data
```

Or:

```sh
./client/run-market-data 127.0.0.1 5000
```

The launcher accepts either no arguments or exactly two arguments:
`<server_ip> <port>`. It does not accept an instrument as a command-line
argument. Enter subscriptions through the interactive protocol instead.

Subscribe to an instrument by entering:

```text
SUBSCRIBE JNST
UNSUBSCRIBE JNST
QUIT
```

The client receives `TRADE` messages for instruments to which it is subscribed.

## Command-line behavior

The server and both interactive clients accept either no arguments or exactly two arguments:

```text
program
program <ip> <port>
```

With no arguments, they use `127.0.0.1:5000`. Any other argument count is
rejected. Ports must be in the range `1-65535`, and addresses must be valid
IPv4 addresses. Trader usernames and market-data subscriptions are protocol
commands entered after connection, not launcher arguments.



## Source layout

- `src/exchange_server.cpp` - event-driven exchange server
- `src/matching_engine.cpp` - per-instrument order books and matching
- `src/command_parser.cpp` - protocol command parsing and validation
- `src/trader_client.cpp` - interactive trader client
- `src/market_data_client.cpp` - interactive market-data client
- `src/idle_connection_generator.cpp` - idle TCP connection generator
- `server/run-server` - server launcher
- `client/run-trader` - trader launcher
- `client/run-market-data` - market-data launcher
