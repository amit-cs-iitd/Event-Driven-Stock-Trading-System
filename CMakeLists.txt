cmake_minimum_required(VERSION 3.10)
project(TradingSystem)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -O3")
include_directories(${CMAKE_SOURCE_DIR})
add_executable(exchange_server src/exchange_server.cpp
			   src/matching_engine.cpp src/command_parser.cpp)
add_executable(trader_client src/trader_client.cpp)
add_executable(market_data_client src/market_data_client.cpp)
add_executable(idle_connection_generator src/idle_connection_generator.cpp)

