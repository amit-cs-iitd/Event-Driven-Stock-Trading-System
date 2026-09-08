#include "includes/command_parser.h"

#include <climits>
#include <sstream>

namespace {

bool ParseInstrumentToken(const std::string& text, Instrument& instrument) {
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

bool ParseNumber(const std::string& text, unsigned int minimum,
                 unsigned int maximum, unsigned int& value) {
  try {
    std::size_t position = 0;
    unsigned long parsed = std::stoul(text, &position);
    if (position != text.size() || parsed < minimum || parsed > maximum)
      return false;
    value = static_cast<unsigned int>(parsed);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

bool HasNoExtraTokens(std::istringstream& request) {
  std::string extra;
  return !(request >> extra);
}

}  // namespace

Command ParseCommand(const std::string& line) {
  Command command;
  std::istringstream request(line);
  std::string name;
  request >> name;

  if (name == "QUIT") {
    command.type =
        HasNoExtraTokens(request) ? CommandType::QUIT : CommandType::INVALID;
    command.error = "invalid QUIT";
  } else if (name == "LOGIN") {
    command.type = CommandType::LOGIN;
    request >> command.username;
    if (command.username.empty() || !HasNoExtraTokens(request)) {
      command.type = CommandType::INVALID;
      command.error = "invalid LOGIN";
    }
  } else if (name == "SUBSCRIBE" || name == "UNSUBSCRIBE") {
    command.type =
        name == "SUBSCRIBE" ? CommandType::SUBSCRIBE : CommandType::UNSUBSCRIBE;
    std::string instrument;
    request >> instrument;
    if (!ParseInstrumentToken(instrument, command.instrument) ||
        !HasNoExtraTokens(request)) {
      command.type = CommandType::INVALID;
      command.error = "invalid instrument";
    }
  } else if (name == "BUY" || name == "SELL") {
    command.type = name == "BUY" ? CommandType::BUY : CommandType::SELL;
    std::string instrument;
    std::string quantity;
    std::string price;
    request >> instrument >> quantity >> price;
    if (!ParseInstrumentToken(instrument, command.instrument) ||
        !ParseNumber(quantity, 1, INT_MAX, command.quantity) ||
        !ParseNumber(price, 1, INT_MAX, command.price) ||
        !HasNoExtraTokens(request)) {
      command.type = CommandType::INVALID;
      command.error = "invalid order";
    }
  } else if (name == "CANCEL") {
    command.type = CommandType::CANCEL;
    std::string orderId;
    request >> orderId;
    if (!ParseNumber(orderId, 0, INT_MAX, command.orderId) ||
        !HasNoExtraTokens(request)) {
      command.type = CommandType::INVALID;
      command.error = "invalid order cancellation";
    }
  } else {
    command.error = "unknown or malformed command";
  }

  return command;
}
