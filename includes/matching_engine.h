#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

using Quantity = std::uint32_t;
using Price = std::uint32_t;
using OrderId = std::uint32_t;
using ClientId = std::uint32_t;

enum class Instrument { JNST, IMCT };
enum class Side { BUY, SELL };
enum class ClientRole { UNKNOWN, TRADER, MARKET_DATA };

constexpr std::size_t InstrumentCount = 2;

struct Execution {
  ClientId ownerId_;
  Side side_;
  Instrument instrument_;
  Quantity quantity_;
  Price price_;
  bool notifyMarket_;
};

class Order {
 public:
  Order(OrderId orderId, Instrument instrument, ClientId ownerId, Side side,
        Price price, Quantity quantity);

  OrderId GetOrderId() const;
  Instrument GetInstrument() const;
  ClientId GetOwnerId() const;
  Side GetSide() const;
  Price GetPrice() const;
  Quantity GetRemainingQuantity() const;
  bool IsFilled() const;
  void Fill(Quantity quantity);

 private:
  OrderId orderId_;
  Instrument instrument_;
  ClientId ownerId_;
  Side side_;
  Price price_;
  Quantity remainingQuantity_;
};

using OrderPointer = std::shared_ptr<Order>;
using OrderQueue = std::deque<OrderPointer>;

class OrderBook {
 public:
  explicit OrderBook(Instrument instrument);
  OrderBook(const OrderBook&) = delete;
  OrderBook& operator=(const OrderBook&) = delete;

  std::vector<Execution> AddOrder(OrderPointer order);
  bool CancelOrder(OrderId orderId, ClientId ownerId);

 private:
  using Levels = std::map<Price, OrderQueue>;

  std::vector<Execution> Match(OrderPointer incoming);
  Instrument instrument_;
  Levels bids_;
  Levels asks_;
  std::unordered_map<OrderId, OrderPointer> orders_;
};

class MatchingEngine {
 public:
  MatchingEngine();

  std::vector<Execution> AddOrder(OrderPointer order);
  bool CancelOrder(OrderId orderId, ClientId ownerId);

 private:
  std::array<OrderBook, InstrumentCount> orderBooks_;
};
