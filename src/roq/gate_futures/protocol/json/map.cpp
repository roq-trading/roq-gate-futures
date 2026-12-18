/* Copyright (c) 2017-2027, Hans Erik Thrane */

#include "roq/gate_futures/protocol/json/map.hpp"

#include "roq/server/tools/log_once.hpp"

using namespace std::literals;

namespace roq {

namespace {
template <typename... Args>
using Helper = detail::MapHelper<Args...>;
}

// gate_futures => roq

// int32_t => roq::Error

template <>
template <>
constexpr Helper<int32_t, std::string_view>::operator std::optional<roq::Error>() const {
  auto &[value, description] = args_;
  switch (value) {
    case 0:
      return roq::Error::UNDEFINED;
    case 200:
      return roq::Error::UNDEFINED;
    case 400:
      return Error::TOO_LATE_TO_MODIFY_OR_CANCEL;
    case 404:
      return Error::TOO_LATE_TO_MODIFY_OR_CANCEL;
  }
  static server::tools::LogOnce LOG_ONCE{"error_code"sv};
  LOG_ONCE(description, value);
  return Error::UNKNOWN;
}

static_assert(Helper{int32_t{0}, ""sv} == roq::Error::UNDEFINED);
static_assert(Helper{int32_t{200}, ""sv} == roq::Error::UNDEFINED);

template <>
template <>
std::optional<roq::Error> Map<int32_t, std::string_view>::helper() const {
  return Helper{args_};
}

// gate_futures::protocol::json::FinishAs ==> roq::OrderStatus

template <>
template <>
constexpr Helper<gate_futures::protocol::json::FinishAs>::operator std::optional<roq::OrderStatus>() const {
  switch (std::get<0>(args_)) {
    using enum gate_futures::protocol::json::FinishAs::type_t;
    case UNDEFINED_INTERNAL:
      return roq::OrderStatus::UNDEFINED;
    case UNKNOWN_INTERNAL:
      return roq::OrderStatus::UNDEFINED;
    case FILLED:
      return roq::OrderStatus::COMPLETED;
    case CANCELLED:
      return roq::OrderStatus::CANCELED;
    case LIQUIDATED:
      return roq::OrderStatus::CANCELED;
    case IOC:
      return roq::OrderStatus::COMPLETED;  // XXX ???
    case AUTO_DELEVERAGED:
      return roq::OrderStatus::CANCELED;  // XXX ???
    case REDUCE_ONLY:
      return roq::OrderStatus::CANCELED;
    case POSITION_CLOSE:
      return roq::OrderStatus::CANCELED;
    case STP:
      return roq::OrderStatus::CANCELED;
    case NEW:
      return roq::OrderStatus::WORKING;
    case UPDATE:
      return roq::OrderStatus::WORKING;
    case REDUCE_OUT:
      return roq::OrderStatus::WORKING;  // XXX ???
  }
  return {};
}

static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::UNDEFINED_INTERNAL}} == roq::OrderStatus::UNDEFINED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::FILLED}} == roq::OrderStatus::COMPLETED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::CANCELLED}} == roq::OrderStatus::CANCELED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::LIQUIDATED}} == roq::OrderStatus::CANCELED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::IOC}} == roq::OrderStatus::COMPLETED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::AUTO_DELEVERAGED}} == roq::OrderStatus::CANCELED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::REDUCE_ONLY}} == roq::OrderStatus::CANCELED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::POSITION_CLOSE}} == roq::OrderStatus::CANCELED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::STP}} == roq::OrderStatus::CANCELED);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::NEW}} == roq::OrderStatus::WORKING);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::UPDATE}} == roq::OrderStatus::WORKING);
static_assert(Helper{gate_futures::protocol::json::FinishAs{gate_futures::protocol::json::FinishAs::REDUCE_OUT}} == roq::OrderStatus::WORKING);

template <>
template <>
std::optional<roq::OrderStatus> Map<gate_futures::protocol::json::FinishAs>::helper() const {
  return Helper{args_};
}

// gate_futures::protocol::json::Role ==> roq::Liquidity

template <>
template <>
constexpr Helper<gate_futures::protocol::json::Role>::operator std::optional<roq::Liquidity>() const {
  switch (std::get<0>(args_)) {
    using enum gate_futures::protocol::json::Role::type_t;
    case UNDEFINED_INTERNAL:
      return roq::Liquidity::UNDEFINED;
    case UNKNOWN_INTERNAL:
      return roq::Liquidity::UNDEFINED;
    case MAKER:
      return roq::Liquidity::MAKER;
    case TAKER:
      return roq::Liquidity::TAKER;
  }
  return {};
}

static_assert(Helper{gate_futures::protocol::json::Role{gate_futures::protocol::json::Role::UNDEFINED_INTERNAL}} == roq::Liquidity::UNDEFINED);
static_assert(Helper{gate_futures::protocol::json::Role{gate_futures::protocol::json::Role::MAKER}} == roq::Liquidity::MAKER);
static_assert(Helper{gate_futures::protocol::json::Role{gate_futures::protocol::json::Role::TAKER}} == roq::Liquidity::TAKER);

template <>
template <>
std::optional<roq::Liquidity> Map<gate_futures::protocol::json::Role>::helper() const {
  return Helper{args_};
}

// gate_futures::protocol::json::TIF ==> roq::TimeInForce

template <>
template <>
constexpr Helper<gate_futures::protocol::json::TIF>::operator std::optional<roq::TimeInForce>() const {
  switch (std::get<0>(args_)) {
    using enum gate_futures::protocol::json::TIF::type_t;
    case UNDEFINED_INTERNAL:
      return roq::TimeInForce::UNDEFINED;
    case UNKNOWN_INTERNAL:
      return roq::TimeInForce::UNDEFINED;
    case GTC:
      return roq::TimeInForce::GTC;
    case FOK:
      return roq::TimeInForce::FOK;
    case POC:
      return roq::TimeInForce::GTC;  // note!
    case IOC:
      return roq::TimeInForce::IOC;
  }
  return {};
}

static_assert(Helper{gate_futures::protocol::json::TIF{gate_futures::protocol::json::TIF::UNDEFINED_INTERNAL}} == roq::TimeInForce::UNDEFINED);
static_assert(Helper{gate_futures::protocol::json::TIF{gate_futures::protocol::json::TIF::GTC}} == roq::TimeInForce::GTC);
static_assert(Helper{gate_futures::protocol::json::TIF{gate_futures::protocol::json::TIF::FOK}} == roq::TimeInForce::FOK);
static_assert(Helper{gate_futures::protocol::json::TIF{gate_futures::protocol::json::TIF::POC}} == roq::TimeInForce::GTC);
static_assert(Helper{gate_futures::protocol::json::TIF{gate_futures::protocol::json::TIF::IOC}} == roq::TimeInForce::IOC);

template <>
template <>
std::optional<roq::TimeInForce> Map<gate_futures::protocol::json::TIF>::helper() const {
  return Helper{args_};
}

}  // namespace roq
