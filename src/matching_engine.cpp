#include "includes/matching_engine.h"

#include <algorithm>
#include <stdexcept>

Order::Order(OrderId orderId, Instrument instrument, ClientId ownerId,
             Side side, Price price, Quantity quantity)
    : orderId_{orderId},
      instrument_{instrument},
      ownerId_{ownerId},
      side_{side},
      price_{price},
      remainingQuantity_{quantity} {}

OrderId Order::GetOrderId() const { return orderId_; }
Instrument Order::GetInstrument() const { return instrument_; }
ClientId Order::GetOwnerId() const { return ownerId_; }
Side Order::GetSide() const { return side_; }
Price Order::GetPrice() const { return price_; }
Quantity Order::GetRemainingQuantity() const { return remainingQuantity_; }
bool Order::IsFilled() const { return remainingQuantity_ == 0; }

void Order::Fill(Quantity quantity) {
  if (quantity > remainingQuantity_)
    throw std::logic_error("order fill exceeds remaining quantity");
  remainingQuantity_ -= quantity;
}

OrderBook::OrderBook(Instrument instrument) : instrument_{instrument} {}

std::vector<Execution> OrderBook::AddOrder(OrderPointer order) {
  if (order->GetInstrument() != instrument_ ||
      orders_.find(order->GetOrderId()) != orders_.end())
    return {};

  orders_.emplace(order->GetOrderId(), order);
  auto& levels = order->GetSide() == Side::BUY ? bids_ : asks_;
  levels[order->GetPrice()].push_back(order);
  return Match(order);
}

std::vector<Execution> OrderBook::Match(OrderPointer incoming) {
  auto& opposing = incoming->GetSide() == Side::BUY ? asks_ : bids_;
  std::vector<Execution> executions;

  while (!incoming->IsFilled() && !opposing.empty()) {
    auto level = opposing.begin();
    if (level->first != incoming->GetPrice()) break;

    auto& queue = level->second;
    while (!incoming->IsFilled() && !queue.empty()) {
      OrderPointer resting = queue.front();
      Quantity quantity = std::min(incoming->GetRemainingQuantity(),
                                   resting->GetRemainingQuantity());
      incoming->Fill(quantity);
      resting->Fill(quantity);

      executions.push_back(Execution{incoming->GetOwnerId(),
                                     incoming->GetSide(), instrument_, quantity,
                                     incoming->GetPrice(), true});
      executions.push_back(Execution{resting->GetOwnerId(), resting->GetSide(),
                                     instrument_, quantity, resting->GetPrice(),
                                     false});

      if (resting->IsFilled()) {
        orders_.erase(resting->GetOrderId());
        queue.pop_front();
      }
    }

    if (queue.empty()) opposing.erase(level);
  }

  if (incoming->IsFilled()) {
    auto& ownLevels = incoming->GetSide() == Side::BUY ? bids_ : asks_;
    auto level = ownLevels.find(incoming->GetPrice());
    if (level != ownLevels.end()) {
      auto& queue = level->second;
      queue.erase(std::find(queue.begin(), queue.end(), incoming));
      if (queue.empty()) ownLevels.erase(level);
    }
    orders_.erase(incoming->GetOrderId());
  }

  return executions;
}

bool OrderBook::CancelOrder(OrderId orderId, ClientId ownerId) {
  auto order = orders_.find(orderId);
  if (order == orders_.end() || order->second->GetOwnerId() != ownerId)
    return false;

  auto& levels = order->second->GetSide() == Side::BUY ? bids_ : asks_;
  auto level = levels.find(order->second->GetPrice());
  if (level != levels.end()) {
    auto& queue = level->second;
    queue.erase(std::find(queue.begin(), queue.end(), order->second));
    if (queue.empty()) levels.erase(level);
  }
  orders_.erase(order);
  return true;
}

MatchingEngine::MatchingEngine()
    : orderBooks_{OrderBook{Instrument::JNST}, OrderBook{Instrument::IMCT}} {}

std::vector<Execution> MatchingEngine::AddOrder(OrderPointer order) {
  return orderBooks_[static_cast<std::size_t>(order->GetInstrument())].AddOrder(
      std::move(order));
}

bool MatchingEngine::CancelOrder(OrderId orderId, ClientId ownerId) {
  for (auto& orderBook : orderBooks_)
    if (orderBook.CancelOrder(orderId, ownerId)) return true;
  return false;
}
