#pragma once

#include <string>

#include "matching_engine.h"

enum class CommandType {
  INVALID,
  QUIT,
  LOGIN,
  SUBSCRIBE,
  UNSUBSCRIBE,
  BUY,
  SELL,
  CANCEL
};

struct Command {
  CommandType type{CommandType::INVALID};
  Instrument instrument{Instrument::JNST};
  Quantity quantity{};
  Price price{};
  OrderId orderId{};
  std::string username;
  std::string error;
};

Command ParseCommand(const std::string& line);
