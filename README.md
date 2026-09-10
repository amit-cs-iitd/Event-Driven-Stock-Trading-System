# Trading System

A small TCP-based exchange written in C++17. The system includes an exchange server, trader clients, market-data clients, and a connection generator for the scalability experiment.

The server uses the FreeBSD `kqueue` API to handle multiple connections in one event-driven process. Orders are matched independently for `JNST` and `IMCT` at exactly the same price.

## Requirements

The intended environment is the FreeBSD VM used for the assignment.

You will need:

- A C++17 compiler (`clang++` or `g++`)
- CMake 3.10 or newer
- FreeBSD socket and `kqueue` support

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

## Start the server

Using the launcher:

```sh
./server/run-server
```

This listens on `127.0.0.1:8080` by default. A custom address and port can be supplied:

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
./client/run-trader 127.0.0.1 8080
```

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
./client/run-market-data 127.0.0.1 8080
```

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

With no arguments, they use `127.0.0.1:8080`. Any other argument count is rejected. Ports must be in the range `1-65535`, and addresses must be valid IPv4 addresses.

## Scalability experiment

`idle_connection_generator` creates TCP connections without sending application-level data and holds them open until interrupted:

```sh
ulimit -n 100000
./build/idle_connection_generator 127.0.0.1 8080 10000
```

The generator also accepts optional source IPv4 addresses for experiments that use multiple local addresses:

```sh
./build/idle_connection_generator 127.0.0.1 8080 70000 \
    127.0.0.1 127.0.0.2 127.0.0.3 127.0.0.4 127.0.0.5
```

To run Experiments 1-8 sequentially and collect timestamped outputs, packet
captures, process-state snapshots, and ktrace output in separate directories:

```sh
./run_all_experiments.sh
```

The script runs the harness one experiment at a time. It starts `tcpdump` and
an automatic server-state watcher before each run, and uses inherited `ktrace`
so no manual server PID entry is needed during fast phases. Results are stored
under `observations/exp1` through `observations/exp8`. Run it only after
stopping any separately running exchange server.

These aliases must be configured on the FreeBSD loopback interface first. The actual connection limit depends on FreeBSD file-descriptor limits, TCP/socket resources, ephemeral ports, and available VM memory.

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
