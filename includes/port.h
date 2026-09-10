#pragma once
#include <exception>
#include <string>

constexpr unsigned long MAX_PORT_NUMBER = 65535;
using Port = unsigned short;

inline bool ParsePort(const char* text, Port& port) {
  try {
    size_t position = 0;
    unsigned long value = std::stoul(text, &position);
    if (position != std::string(text).size() || value == 0 ||
        value > MAX_PORT_NUMBER)
      return false;
    port = static_cast<Port>(value);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}