/* Copyright (c) 2017-2026, Hans Erik Thrane */

#include "roq/gate_futures/gateway/drop_copy.hpp"

#include "roq/mask.hpp"

#include "roq/utils/common.hpp"
#include "roq/utils/safe_cast.hpp"

#include "roq/utils/exceptions/unhandled.hpp"

#include "roq/utils/metrics/factory.hpp"

#include "roq/core/json/buffer.hpp"

#include "roq/server/oms/exceptions.hpp"

#include "roq/gate_futures/protocol/json/encoder.hpp"
#include "roq/gate_futures/protocol/json/map.hpp"

using namespace std::literals;

namespace roq {
namespace gate_futures {
namespace gateway {

// === CONSTANTS ===

namespace {
auto const NAME = "ex"sv;

auto const SUPPORTS = Mask{
    SupportType::ORDER_ACK,
    SupportType::BATCH_ORDER,
    SupportType::CREATE_ORDER,
    SupportType::CANCEL_ORDER,
    SupportType::ORDER,
    SupportType::TRADE,
    SupportType::POSITION,
    SupportType::FUNDS,
};

size_t const MAX_DECODE_BUFFER_DEPTH = 1;
}  // namespace

// === HELPERS ===

namespace {
auto create_name(auto stream_id) {
  return fmt::format("{}:{}"sv, stream_id, NAME);
}

auto create_connection(auto &handler, auto &settings, auto &context, auto &shared) {
  auto uri = settings.ws.uri;
  auto config = web::socket::Client::Config{
      // connection
      .interface = {},
      .uris = {&uri, 1},
      .host = {},
      .validate_certificate = settings.net.tls_validate_certificate,
      // connection manager
      .connection_timeout = settings.net.connection_timeout,
      .disconnect_on_idle_timeout = {},
      .always_reconnect = true,
      // proxy
      .proxy = {},
      // http
      .user_agent = ROQ_PACKAGE_NAME,
      .request_timeout = {},
      .ping_frequency = settings.ws.ping_freq,
      // implementation
      .decode_buffer_size = settings.misc.decode_buffer_size,
      .encode_buffer_size = settings.misc.encode_buffer_size,
  };
  return web::socket::Client::create(handler, context, config, shared.throttle, []() { return std::string(); });
}

struct create_metrics final : public utils::metrics::Factory {
  create_metrics(auto &settings, auto &group, auto const &function) : utils::metrics::Factory{settings.app.name, group, function} {}
};

std::string_view get_client_order_id(auto &text) {
  if (!text.starts_with("t-"sv)) {
    return {};
  }
  return text.substr(2);
}

OrderStatus get_order_status(protocol::json::FinishAs finish_as, protocol::json::OrderStatus status) {
  auto result = map(finish_as).template get<OrderStatus>();
  if (result != OrderStatus{}) {
    return result;
  }
  if (status == protocol::json::OrderStatus::OPEN) {
    return OrderStatus::WORKING;
  }
  log::fatal("Unexpected: result={}"sv, result);
}
}  // namespace

// === IMPLEMENTATION ===

DropCopy::DropCopy(Handler &handler, io::Context &context, uint16_t stream_id, Account &account, Shared &shared, Request &request)
    : server::OrderActionStream{stream_id, account.name, SUPPORTS}, handler_{handler}, name_{create_name(stream_id)},
      connection_{create_connection(*this, shared.settings, context, shared)}, decode_buffer_{shared.settings.misc.decode_buffer_size, MAX_DECODE_BUFFER_DEPTH},
      counter_{
          .disconnect = create_metrics(shared.settings, name_, "disconnect"sv),
      },
      profile_{
          .parse = create_metrics(shared.settings, name_, "parse"sv),
      },
      latency_{
          .ping = create_metrics(shared.settings, name_, "ping"sv),
          .heartbeat = create_metrics(shared.settings, name_, "heartbeat"sv),
      },
      account_{account}, shared_{shared}, request_{request}, download_{{}, [this](auto &event) { return download(event); }} {
}

// server::Stream

void DropCopy::operator()(metrics::Writer &writer) const {
  writer
      // counter
      .write(counter_.disconnect, metrics::Type::COUNTER)
      // profile
      .write(profile_.parse, metrics::Type::PROFILE)
      // latency
      .write(latency_.ping, metrics::Type::LATENCY)
      .write(latency_.heartbeat, metrics::Type::LATENCY);
}

void DropCopy::operator()(Trace<Start> const &event) {
  (*connection_)(event);
}

void DropCopy::operator()(Trace<Stop> const &event) {
  (*connection_)(event);
}

void DropCopy::operator()(Trace<Timer> const &event) {
  auto &[trace_info, timer] = event;
  if ((*connection_)(event)) {
    check_request_queue(trace_info);
    if (ready()) {
      check_stale_orders_2(trace_info);
    }
  }
}

void DropCopy::operator()(Trace<ConnectionStatus> const &event, std::string_view const &reason) {
  auto &[trace_info, connection_status] = event;
  if (update(connection_status, reason)) {
    auto stream_status = StreamStatus{
        .stream_id = stream_id,
        .account = account,
        .supports = supports,
        .transport = Transport::TCP,
        .protocol = Protocol::WS,
        .encoding = {Encoding::JSON},
        .priority = Priority::PRIMARY,
        .connection_status = connection_status,
        .reason = reason,
        .interface = (*connection_).get_interface(),
        .proxy = (*connection_).get_proxy(),
        .peer = (*connection_).get_current_peer(),
        .authority = (*connection_).get_current_authority(),
        .path = (*connection_).get_current_path(),
    };
    log::info("stream_status={}"sv, stream_status);
    create_trace_and_dispatch(shared_.dispatcher, trace_info, stream_status);
  }
}

// server::OrderActionStream

void DropCopy::operator()(Trace<server::oms::Batch> const &event) {
  auto &[trace_info, batch] = event;
  std::pair<uint8_t, std::vector<uint64_t>> order_ids;
  order_ids.first = batch.user_id;
  auto message = protocol::json::Encoder::order_batch_place(encode_buffer_, event, ++request_id_, order_ids.second);
  log::debug(R"(message="{}")"sv, message);
  (*connection_).send_text(message);
  batch_order_ids_.emplace_back(std::move(order_ids));
}

void DropCopy::operator()(
    Trace<CreateOrder> const &event, server::oms::Order const &order, server::oms::RefData const &ref_data, std::string_view const &request_id) {
  auto message = protocol::json::Encoder::order_place(encode_buffer_, event, order, ref_data, request_id, ++request_id_);
  log::debug(R"(message="{}")"sv, message);
  (*connection_).send_text(message);
}

void DropCopy::operator()(
    Trace<ModifyOrder> const &event,
    server::oms::Order const &order,
    server::oms::RefData const &ref_data,
    std::string_view const &request_id,
    std::string_view const &previous_request_id) {
  auto message = protocol::json::Encoder::order_amend(encode_buffer_, event, order, ref_data, request_id, previous_request_id, ++request_id_);
  log::debug(R"(message="{}")"sv, message);
  (*connection_).send_text(message);
}

void DropCopy::operator()(
    Trace<CancelOrder> const &event,
    server::oms::Order const &order,
    server::oms::RefData const &ref_data,
    std::string_view const &request_id,
    std::string_view const &previous_request_id) {
  auto message = protocol::json::Encoder::order_cancel(encode_buffer_, event, order, ref_data, request_id, previous_request_id, ++request_id_);
  log::debug(R"(message="{}")"sv, message);
  (*connection_).send_text(message);
}

void DropCopy::operator()(Trace<CancelAllOrders> const &event, std::string_view const &request_id) {
  auto helper = [&](auto &symbol) {
    auto message = protocol::json::Encoder::order_cancel_cp(encode_buffer_, event, request_id, ++request_id_, symbol);
    log::debug(R"(message="{}")"sv, message);
    (*connection_).send_text(message);
  };
  if (shared_.dispatcher.get_all_order_symbols(helper, account_.name)) {
  } else {
    log::warn("DEBUG *** NO ORDERS ***"sv);
  }
}

// web::socket::Client::Handler

void DropCopy::operator()(Trace<web::socket::Connected> const &) {
}

void DropCopy::operator()(Trace<web::socket::Disconnected> const &event) {
  auto &[trace_info, disconnected] = event;
  ++counter_.disconnect;
  publish(trace_info, ConnectionStatus::DISCONNECTED);
  download_.reset();
  logon_timeout_ = {};
  next_ping_ = {};
  download_stale_orders_counter_ = {};
  batch_order_ids_.clear();
}

void DropCopy::operator()(Trace<web::socket::Ready> const &event) {
  auto &[trace_info, ready] = event;
  publish(trace_info, ConnectionStatus::AUTHENTICATING);
  send_login(trace_info);
}

void DropCopy::operator()(Trace<web::socket::Close> const &event) {
  auto &[trace_info, close] = event;
  log::warn("close={}"sv, close);
}

void DropCopy::operator()(Trace<web::socket::Latency> const &event) {
  auto &[trace_info, latency] = event;
  auto external_latency = ExternalLatency{
      .stream_id = stream_id,
      .account = account,
      .latency = latency.sample,
  };
  create_trace_and_dispatch(shared_.dispatcher, trace_info, external_latency);
  latency_.ping.update(latency.sample);
}

void DropCopy::operator()(Trace<web::socket::Text> const &event) {
  auto &[trace_info, text] = event;
  parse(trace_info, text.payload);
}

void DropCopy::operator()(Trace<web::socket::Binary> const &) {
  log::fatal("Unexpected"sv);
}

// core::Download

int32_t DropCopy::download(Trace<State> const &event) {
  auto &[trace_info, state] = event;
  switch (state) {
    using enum State;
    case UNDEFINED:
      assert(false);
      break;
    case SUBSCRIBE_BALANCES:
      publish(trace_info, ConnectionStatus::DOWNLOADING, state);
      subscribe_balances(trace_info);
      return 1;
    case GET_BALANCES:
      publish(trace_info, ConnectionStatus::DOWNLOADING, state);
      request_.balances.request(trace_info);
      return 1;
    case SUBSCRIBE_POSITIONS:
      publish(trace_info, ConnectionStatus::DOWNLOADING, state);
      subscribe_positions(trace_info);
      return 1;
    case GET_POSITIONS:
      publish(trace_info, ConnectionStatus::DOWNLOADING, state);
      request_.positions.request(trace_info);
      return 1;
    case SUBSCRIBE_ORDERS:
      publish(trace_info, ConnectionStatus::DOWNLOADING, state);
      subscribe_orders(trace_info);
      return 1;
    case GET_OPEN_ORDERS:
      publish(trace_info, ConnectionStatus::DOWNLOADING, state);
      get_open_orders(trace_info);
      return 1;
    case GET_STALE_ORDERS:
      if (download_stale_orders_counter_) {
        publish(trace_info, ConnectionStatus::DOWNLOADING, state);
        return 1;
      } else {
        return 0;
      }
    case SUBSCRIBE_TRADES:
      publish(trace_info, ConnectionStatus::DOWNLOADING, state);
      subscribe_trades(trace_info);
      return 1;
    case GET_TRADES:
      if (shared_.settings.download.trades_lookback.count()) {
        publish(trace_info, ConnectionStatus::DOWNLOADING, state);
        request_.trades.request(trace_info);
        return 1;
      } else {
        return 0;
      }
    case DONE:
      publish(trace_info, ConnectionStatus::READY);
      return 0;
  }
  assert(false);
  return 0;
}

// protocol::json::TradeParser::Handler

void DropCopy::operator()(Trace<protocol::json::TradeLogin> const &event) {
  auto &[trace_info, trade_login] = event;
  log::info<5>("trade_login={}"sv, trade_login);
  if (trade_login.header.status == 200) {
    if (trade_login.data.result.uid <= 0) {
      log::fatal("Unexpected: user_id must be positive (trade_login={})"sv, trade_login);
    }
    user_id_ = trade_login.data.result.uid;
    download_.begin(trace_info);
  } else {
    if (shared_.settings.app.disable_strict_logon) {
      log::error("[{}] trade_login={}"sv, account_.name, trade_login);
      log::warn("Disconnecting..."sv);
      (*connection_).close();
    } else {
      log::fatal("[{}] trade_login={}"sv, account_.name, trade_login);
    }
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeSubscribe> const &event) {
  auto &[trace_info, subscribe] = event;
  if (subscribe.result.status != protocol::json::Status::SUCCESS) {
    log::fatal("subscribe={}"sv, subscribe);
  }
  switch (subscribe.channel) {
    using enum protocol::json::Channel::type_t;
    case UNDEFINED_INTERNAL:
    case UNKNOWN_INTERNAL:
    case TICKERS:
    case TRADES:
    case BOOK_TICKER:
    case ORDER_BOOK_UPDATE:
    case CANDLESTICKS:
    case LOGIN:
      break;
    case BALANCES:
      download_.check(trace_info, State::SUBSCRIBE_BALANCES);
      break;
    case POSITIONS:
      download_.check(trace_info, State::SUBSCRIBE_POSITIONS);
      break;
    case ORDERS:
      download_.check(trace_info, State::SUBSCRIBE_ORDERS);
      break;
    case USERTRADES:
      download_.check(trace_info, State::SUBSCRIBE_TRADES);
      break;
    case ORDER_PLACE:
    case ORDER_AMEND:
    case ORDER_CANCEL:
    case ORDER_CANCEL_CP:
    case ORDER_LIST:
    case ORDER_STATUS:
    case FUTURES_SYSTEM:
    case ORDER_BATCH_PLACE:
      break;
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeBalances> const &event) {
  auto &[trace_info, balances] = event;
  for (auto &item : balances.result) {
    auto funds_update = FundsUpdate{
        .stream_id = stream_id,
        .account = account_.name,
        .currency = item.currency,
        .margin_mode = {},  // XXX ???
        .balance = item.balance,
        .hold = NaN,
        .borrowed = NaN,
        .unrealized_pnl = NaN,
        .external_account = {},
        .update_type = UpdateType::INCREMENTAL,
        .exchange_time_utc = item.time_ms,
        .sending_time_utc = balances.time_ms,
    };
    create_trace_and_dispatch(shared_.dispatcher, trace_info, funds_update, true);
  }
}

void DropCopy::operator()(Trace<protocol::json::TradePositions> const &event) {
  auto &[trace_info, positions] = event;
  for (auto &item : positions.result) {
    if (shared_.dispatcher.discard_symbol(item.contract)) {
      continue;
    }
    auto exchange_time_utc = [&]() -> std::chrono::nanoseconds {
      assert(item.time_ms.count() != 0);
      return item.time_ms;
    }();
    auto margin_mode = [&]() -> MarginMode {
      return {};  // XXX TODO item.mode ???
    }();
    auto long_quantity = std::max<double>(0.0, utils::safe_cast(item.size));
    auto short_quantity = std::max<double>(0.0, utils::safe_cast(-item.size));
    auto position_update = PositionUpdate{
        .stream_id = stream_id,
        .account = account_.name,
        .exchange = shared_.settings.exchange,
        .symbol = item.contract,
        .margin_mode = margin_mode,
        .external_account = {},
        .long_quantity = long_quantity,
        .short_quantity = short_quantity,
        .update_type = UpdateType::INCREMENTAL,
        .exchange_time_utc = exchange_time_utc,
        .sending_time_utc = positions.time_ms,
    };
    log::debug("position_update={}"sv, position_update);
    create_trace_and_dispatch(shared_.dispatcher, trace_info, position_update, true);
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeOrders> const &event) {
  auto &[trace_info, orders] = event;
  auto helper = [&](auto &order_update) { create_trace_and_dispatch(shared_.dispatcher, trace_info, order_update, stream_id); };
  for (auto &item : orders.result) {
    log::info<2>("item={}"sv, item);
    create_order_update(helper, item, UpdateType::INCREMENTAL);
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeTrades> const &event) {
  auto &[trace_info, trades] = event;
  for (auto &item : trades.result) {
    log::info<2>("item={}"sv, item);
    auto client_order_id = get_client_order_id(item.text);
    if (std::empty(client_order_id)) {
      log::warn("*** EXTERNAL ORDER ***"sv);
      continue;
    }
    auto exchange_time_utc = [&]() -> std::chrono::nanoseconds {
      assert(item.create_time_ms.count() != 0);
      return item.create_time_ms;
    }();
    auto external_order_id = fmt::format("{}"sv, item.order_id);
    auto side = item.size < 0 ? Side::SELL : Side::BUY;
    auto quantity = static_cast<double>(std::abs(item.size));
    auto ref_data = shared_.dispatcher.get_ref_data(shared_.settings.exchange, item.contract);
    auto profit_loss_amount = utils::compute_profit_loss_amount(side, quantity, item.price, ref_data.multiplier);
    auto fill = Fill{
        .exchange_time_utc = exchange_time_utc,
        .external_trade_id = item.id,
        .quantity = quantity,
        .price = item.price,
        .liquidity = map(item.role),
        .commission_amount = item.fee,  // ???
        .commission_currency = {},
        .base_amount = NaN,
        .quote_amount = NaN,
        .profit_loss_amount = profit_loss_amount,
    };
    auto trade_update = TradeUpdate{
        .stream_id = stream_id,
        .account = account_.name,
        .order_id = {},
        .exchange = shared_.settings.exchange,
        .symbol = item.contract,
        .side = side,
        .position_effect = {},
        .margin_mode = {},
        .quantity_type = {},
        .create_time_utc = exchange_time_utc,
        .update_time_utc = exchange_time_utc,
        .external_account = {},
        .external_order_id = external_order_id,
        .client_order_id = client_order_id,
        .fills = {&fill, 1},
        .routing_id = {},
        .update_type = UpdateType::INCREMENTAL,  // ???
        .sending_time_utc = trades.time_ms,
        .user = {},
        .strategy_id = {},
    };
    create_trace_and_dispatch(shared_.dispatcher, trace_info, trade_update, true, SOURCE_NONE);
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeOrderBatchPlace> const &event) {
  auto &[trace_info, order_batch_place] = event;
  if (std::empty(batch_order_ids_)) {
    log::fatal("Unexpected"sv);
  }
  auto &[user_id, order_ids] = batch_order_ids_.front();
  if (std::size(order_ids) != std::size(order_batch_place.data.result)) {
    log::fatal("Unexpected: {}/{}"sv, std::size(order_ids), std::size(order_batch_place.data.result));
  }
  auto helper = [&](size_t index, auto &item, auto status) {
    auto order_id = order_ids[index];
    auto external_order_id = [&]() -> std::string {
      if (item.id) {
        return fmt::format("{}"sv, item.id);  // alloc
      }
      return {};
    }();
    auto client_order_id = get_client_order_id(item.text);
    auto response = server::oms::Response{
        .request_type = RequestType::CREATE_ORDER,
        .origin = Origin::EXCHANGE,
        .request_status = status,
        .error = {},
        .text = item.label,
        .version = 1,
        .request_id = {},
        .external_trace_id = {},
        .external_order_id = external_order_id,
        .client_order_id = client_order_id,
        .quantity = NaN,
        .price = NaN,
    };
    create_trace_and_dispatch(shared_.dispatcher, trace_info, response, stream_id, user_id, order_id);
  };
  if (order_batch_place.header.status == 200) {
    for (size_t i = 0; i < std::size(order_batch_place.data.result); ++i) {
      auto &item = order_batch_place.data.result[i];
      if (!item.succeeded) {
        helper(i, item, RequestStatus::REJECTED);
      } else if (shared_.settings.app.disable_strict_order_ack) {
        helper(i, item, RequestStatus::ACCEPTED);
      }
    }
  } else {
    // XXX FIXME TODO how to trigger?
  }
  batch_order_ids_.pop_front();
}

void DropCopy::operator()(Trace<protocol::json::TradeOrderPlace> const &event) {
  auto &[trace_info, order_place] = event;
  if (order_place.header.status != 200) {
    auto response = server::oms::Response{
        .request_type = RequestType::CREATE_ORDER,
        .origin = Origin::EXCHANGE,
        .request_status = RequestStatus::REJECTED,
        .error = map(order_place.header.status),
        .text = order_place.data.errs.message,
        .version = 1,
        .request_id = order_place.request_id,
        .external_trace_id = {},
        .external_order_id = {},
        .client_order_id = {},
        .quantity = NaN,
        .price = NaN,
    };
    create_trace_and_dispatch(shared_.dispatcher, trace_info, response, stream_id);
  } else if (shared_.settings.app.disable_strict_order_ack) {
    auto &result = order_place.data.result;
    // note! first ack doesn't contain the actual order (probably just validation)
    if (!std::empty(result.text)) {
      auto helper = [&](auto &order_update) {
        auto response = server::oms::Response{
            .request_type = RequestType::CREATE_ORDER,
            .origin = Origin::EXCHANGE,
            .request_status = RequestStatus::ACCEPTED,
            .error = {},
            .text = {},
            .version = {},
            .request_id = order_place.request_id,
            .external_trace_id = {},
            .external_order_id = order_update.external_order_id,
            .client_order_id = order_update.client_order_id,
            .quantity = NaN,
            .price = NaN,
        };
        create_trace_and_dispatch(shared_.dispatcher, trace_info, response, order_update, stream_id);
      };
      create_order_update(helper, result, UpdateType::INCREMENTAL);
    }
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeOrderAmend> const &event) {
  auto &[trace_info, order_amend] = event;
  auto &header = order_amend.header;
  if (header.status != 200) {
    auto response = server::oms::Response{
        .request_type = RequestType::MODIFY_ORDER,
        .origin = Origin::EXCHANGE,
        .request_status = RequestStatus::REJECTED,
        .error = map(header.status),
        .text = order_amend.data.errs.message,
        .version = {},
        .request_id = order_amend.request_id,
        .external_trace_id = {},
        .external_order_id = {},
        .client_order_id = {},
        .quantity = NaN,
        .price = NaN,
    };
    create_trace_and_dispatch(shared_.dispatcher, trace_info, response, stream_id);
  } else if (shared_.settings.app.disable_strict_order_ack) {
    auto helper = [&](auto &order_update) {
      auto response = server::oms::Response{
          .request_type = RequestType::MODIFY_ORDER,
          .origin = Origin::EXCHANGE,
          .request_status = RequestStatus::ACCEPTED,
          .error = {},
          .text = {},
          .version = {},
          .request_id = order_amend.request_id,
          .external_trace_id = {},
          .external_order_id = order_update.external_order_id,
          .client_order_id = order_update.client_order_id,
          .quantity = NaN,
          .price = NaN,
      };
      create_trace_and_dispatch(shared_.dispatcher, trace_info, response, order_update, stream_id);
    };
    create_order_update(helper, order_amend.data.result, UpdateType::INCREMENTAL);
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeOrderCancel> const &event) {
  auto &[trace_info, order_cancel] = event;
  log::warn("DEBUG order_cancel={}"sv, order_cancel);
  auto &header = order_cancel.header;
  if (header.status != 200) {
    auto response = server::oms::Response{
        .request_type = RequestType::CANCEL_ORDER,
        .origin = Origin::EXCHANGE,
        .request_status = RequestStatus::REJECTED,
        .error = map(header.status),
        .text = order_cancel.data.errs.message,
        .version = {},
        .request_id = order_cancel.request_id,
        .external_trace_id = {},
        .external_order_id = {},
        .client_order_id = {},
        .quantity = NaN,
        .price = NaN,
    };
    create_trace_and_dispatch(shared_.dispatcher, trace_info, response, stream_id);
  } else if (shared_.settings.app.disable_strict_order_ack) {
    auto helper = [&](auto &order_update) {
      auto response = server::oms::Response{
          .request_type = RequestType::CANCEL_ORDER,
          .origin = Origin::EXCHANGE,
          .request_status = RequestStatus::ACCEPTED,
          .error = {},
          .text = {},
          .version = {},
          .request_id = order_cancel.request_id,
          .external_trace_id = {},
          .external_order_id = order_update.external_order_id,
          .client_order_id = order_update.client_order_id,
          .quantity = NaN,
          .price = NaN,
      };
      create_trace_and_dispatch(shared_.dispatcher, trace_info, response, order_update, stream_id);
    };
    create_order_update(helper, order_cancel.data.result, UpdateType::INCREMENTAL);
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeOrderCancelCP> const &event) {
  auto &[trace_info, order_cancel_cp] = event;
  auto &header = order_cancel_cp.header;
  if (header.status != 200) {
    auto cancel_all_orders_ack = CancelAllOrdersAck{
        .stream_id = stream_id,
        .account = account_.name,
        .order_id = {},
        .exchange = {},
        .symbol = {},
        .side = {},
        .origin = Origin::EXCHANGE,
        .request_status = RequestStatus::REJECTED,
        .error = Error::UNKNOWN,  // XXX TODO parse error code
        .text = order_cancel_cp.data.errs.message,
        .request_id = order_cancel_cp.request_id,
        .external_account = {},
        .number_of_affected_orders = {},
        .round_trip_latency = {},
        .user = {},
        .strategy_id = {},
    };
    create_trace_and_dispatch(shared_.dispatcher, trace_info, cancel_all_orders_ack);
  } else if (shared_.settings.app.disable_strict_order_ack) {
    auto cancel_all_orders_ack = CancelAllOrdersAck{
        .stream_id = stream_id,
        .account = account_.name,
        .order_id = {},
        .exchange = {},
        .symbol = {},
        .side = {},
        .origin = Origin::EXCHANGE,
        .request_status = RequestStatus::ACCEPTED,
        .error = {},
        .text = {},
        .request_id = order_cancel_cp.request_id,
        .external_account = {},
        .number_of_affected_orders = {},
        .round_trip_latency = {},
        .user = {},
        .strategy_id = {},
    };
    create_trace_and_dispatch(shared_.dispatcher, trace_info, cancel_all_orders_ack);
  }
}

void DropCopy::operator()(Trace<protocol::json::TradeOrderList> const &event) {
  auto &[trace_info, order_list] = event;
  auto helper = [&](auto &order_update) { create_trace_and_dispatch(shared_.dispatcher, trace_info, order_update, stream_id); };
  log::info<2>("order_list={}"sv, order_list);
  for (auto &item : order_list.data.result) {
    log::info<2>("item={}"sv, item);
    create_order_update(helper, item, UpdateType::SNAPSHOT);
  }
  //
  check_stale_orders(trace_info);  // note! *before* updating download
  auto const STATE = State::GET_OPEN_ORDERS;
  download_.check_relaxed(trace_info, STATE);
}

void DropCopy::operator()(Trace<protocol::json::TradeOrderStatus> const &event) {
  auto &[trace_info, order_status] = event;
  log::info<2>("order_status={}"sv, order_status);
  log::warn("DEBUG order_status={}"sv, order_status);
  auto helper = [&](auto &order_update) { create_trace_and_dispatch(shared_.dispatcher, trace_info, order_update, stream_id); };
  if (order_status.header.status == 404) {  // does not exist
    auto order_update = server::oms::OrderUpdate{
        .account = account_.name,
        .exchange = {},
        .symbol = {},
        .side = {},
        .position_effect = {},
        .margin_mode = {},
        .max_show_quantity = NaN,
        .order_type = {},
        .time_in_force = {},
        .execution_instructions = {},
        .execution_destination = {},
        .create_time_utc = {},
        .update_time_utc = {},
        .external_trace_id = {},
        .external_account = {},
        .external_order_id = {},
        .client_order_id = order_status.request_id,
        .order_status = OrderStatus::REJECTED,
        .error = {},
        .text = {},
        .quantity = NaN,
        .price = NaN,
        .stop_price = NaN,
        .leverage = NaN,
        .remaining_quantity = NaN,
        .traded_quantity = NaN,
        .average_traded_price = NaN,
        .last_traded_quantity = NaN,
        .last_traded_price = NaN,
        .last_liquidity = {},
        .routing_id = {},
        .max_request_version = {},
        .max_response_version = {},
        .max_accepted_version = {},
        .update_type = UpdateType::SNAPSHOT,
        .sending_time_utc = order_status.header.response_time,
    };
    helper(order_update);
  } else {
    create_order_update(helper, order_status.data.result, UpdateType::SNAPSHOT);
  }
  //
  if (download_stale_orders_counter_) {
    --download_stale_orders_counter_;
  } else {
    log::fatal("Unexpected"sv);
  }
  log::warn("DEBUG remaining orders: {}"sv, download_stale_orders_counter_);
  if (download_stale_orders_counter_ == 0) {
    auto const STATE = State::GET_STALE_ORDERS;
    download_.check_relaxed(trace_info, STATE);
  }
}

void DropCopy::operator()(Trace<protocol::json::FuturesSystem> const &event) {
  auto &[trace_info, futures_system] = event;
  log::warn("futures_system={}"sv, futures_system);
  // note! the message says that the exchange will close the connection -- we will just wait
}

template <typename Callback, typename T>
void DropCopy::create_order_update(Callback callback, T const &value, UpdateType update_type) {
  auto client_order_id = get_client_order_id(value.text);
  if (std::empty(client_order_id)) {
    log::warn("*** EXTERNAL ORDER ***"sv);
    return;
  }
  auto external_order_id = fmt::format("{}"sv, value.id);
  auto side = value.size < 0 ? Side::SELL : Side::BUY;
  auto order_type = [&]() -> OrderType {
    if (update_type == UpdateType::SNAPSHOT) {
      return OrderType::LIMIT;  // download orders must be limit
    }
    return {};
  }();
  auto create_time_utc = [&]() -> std::chrono::nanoseconds {
    constexpr bool has_create_time_ms = requires(T const &type) { type.create_time_ms; };
    if constexpr (has_create_time_ms) {
      if (value.create_time_ms.count()) {
        return value.create_time_ms;
      }
    }
    return value.create_time;
  }();
  auto update_time_utc = [&]() -> std::chrono::nanoseconds {
    constexpr bool has_update_time_ms = requires(T const &type) { type.update_time_ms; };
    if constexpr (has_update_time_ms) {
      if (value.update_time_ms.count()) {
        return value.update_time_ms;
      }
    }
    return value.update_time;
  }();
  auto order_status = get_order_status(value.finish_as, value.status);
  auto quantity = static_cast<double>(std::abs(value.size));
  auto remaining_quantity = static_cast<double>(std::abs(value.left));
  auto traded_quantity = quantity - remaining_quantity;
  auto average_traded_price = [&]() -> double {
    if (utils::compare(traded_quantity, 0.0) > 0) {
      return value.fill_price;
    }
    return NaN;
  }();
  auto order_update = server::oms::OrderUpdate{
      .account = account_.name,
      .exchange = shared_.settings.exchange,
      .symbol = value.contract,
      .side = side,
      .position_effect = {},
      .margin_mode = {},
      .max_show_quantity = NaN,
      .order_type = order_type,
      .time_in_force = map(value.tif),
      .execution_instructions = {},
      .execution_destination = {},
      .create_time_utc = create_time_utc,
      .update_time_utc = update_time_utc,
      .external_trace_id = {},
      .external_account = {},
      .external_order_id = external_order_id,
      .client_order_id = client_order_id,
      .order_status = order_status,
      .error = {},
      .text = {},
      .quantity = quantity,
      .price = value.price,
      .stop_price = NaN,
      .leverage = NaN,
      .remaining_quantity = remaining_quantity,
      .traded_quantity = traded_quantity,
      .average_traded_price = average_traded_price,
      .last_traded_quantity = NaN,
      .last_traded_price = NaN,
      .last_liquidity = {},
      .routing_id = {},
      .max_request_version = {},
      .max_response_version = {},
      .max_accepted_version = {},
      .update_type = update_type,
      .sending_time_utc = value.update_time,
  };
  callback(order_update);
}

// helpers

void DropCopy::send_login(TraceInfo const &trace_info) {
  auto request_id = ++request_id_;
  auto now = std::chrono::duration_cast<std::chrono::seconds>(trace_info.origin_create_time_utc);
  auto event = "api"sv;
  auto channel = "futures.login"sv;
  auto signature = account_.create_signature_login(event, channel, {}, now);
  auto message = fmt::format(
      R"({{)"
      R"("id":{},)"
      R"("time":{},)"
      R"("channel":"{}",)"
      R"("event":"{}",)"
      R"("payload":{{)"
      R"("req_id":"{}",)"
      R"("timestamp":"{}",)"
      R"("api_key":"{}",)"
      R"("signature":"{}")"
      R"(}})"
      R"(}})"sv,
      request_id,
      now.count(),
      channel,
      event,
      request_id,
      now.count(),
      account_.get_key(),
      signature);
  log::debug(R"(message="{}")"sv, message);
  (*connection_).send_text(message);
}

void DropCopy::subscribe_balances(TraceInfo const &trace_info) {
  assert(user_id_);
  auto payload = fmt::format(R"(["{}"])"sv, user_id_);
  subscribe(trace_info, "futures.balances"sv, "subscribe"sv, payload);
}

void DropCopy::subscribe_positions(TraceInfo const &trace_info) {
  assert(user_id_);
  auto payload = fmt::format(R"(["{}","!all"])"sv, user_id_);
  subscribe(trace_info, "futures.positions"sv, "subscribe"sv, payload);
}

void DropCopy::subscribe_orders(TraceInfo const &trace_info) {
  assert(user_id_);
  auto payload = fmt::format(R"(["{}","!all"])"sv, user_id_);
  subscribe(trace_info, "futures.orders"sv, "subscribe"sv, payload);
}

void DropCopy::subscribe_trades(TraceInfo const &trace_info) {
  assert(user_id_);
  auto payload = fmt::format(R"(["{}","!all"])"sv, user_id_);
  subscribe(trace_info, "futures.usertrades"sv, "subscribe"sv, payload);
}

void DropCopy::subscribe(TraceInfo const &trace_info, std::string_view const &channel, std::string_view const &event, std::string_view const &payload) {
  auto request_id = ++request_id_;
  auto now = std::chrono::duration_cast<std::chrono::seconds>(trace_info.origin_create_time_utc);
  std::string signature = account_.create_signature(channel, event, now);
  auto message = fmt::format(
      R"({{)"
      R"("id":{},)"
      R"("time":{},)"
      R"("channel":"{}",)"
      R"("event":"{}",)"
      R"("payload":{},)"
      R"("auth":{{)"  // <<== from here it's different from login
      R"("method":"api_key",)"
      R"("KEY":"{}",)"
      R"("SIGN":"{}")"
      R"(}})"
      R"(}})"sv,
      request_id,
      now.count(),
      channel,
      event,
      payload,
      account_.get_key(),
      signature);
  log::debug(R"(message="{}")"sv, message);
  (*connection_).send_text(message);
}

void DropCopy::get_open_orders(TraceInfo const &trace_info) {
  auto request_id = ++request_id_;
  auto now = std::chrono::duration_cast<std::chrono::seconds>(trace_info.origin_create_time_utc);
  auto const channel = "futures.order_list"sv;
  auto const event = "api"sv;
  auto message = fmt::format(
      R"({{)"
      R"("id":{},)"
      R"("time":{},)"
      R"("channel":"{}",)"
      R"("event":"{}",)"
      R"("payload":{{)"
      R"("req_id":"{}",)"
      R"("req_param":{{)"
      R"("status":"open")"
      R"(}})"
      R"(}})"
      R"(}})"sv,
      request_id,
      now.count(),
      channel,
      event,
      request_id);
  log::debug(R"(message="{}")"sv, message);
  (*connection_).send_text(message);
}

void DropCopy::get_single_order_status(
    TraceInfo const &trace_info, std::string_view const &client_order_id, std::string_view const &external_order_id, std::string_view const &settlement_coin) {
  auto now = std::chrono::duration_cast<std::chrono::seconds>(trace_info.origin_create_time_utc);
  auto const channel = "futures.order_status"sv;
  auto const event = "api"sv;
  encode_buffer_.clear();
  fmt::format_to(
      std::back_inserter(encode_buffer_),
      R"({{)"
      R"("id":{},)"
      R"("time":{},)"
      R"("channel":"{}",)"
      R"("event":"{}",)"
      R"("payload":{{)"
      R"("req_id":"{}",)"
      R"("req_param":{{)"
      R"("settle":"{}",)"sv,
      ++request_id_,
      now.count(),
      channel,
      event,
      client_order_id,
      settlement_coin);
  if (std::empty(external_order_id)) {
    fmt::format_to(
        std::back_inserter(encode_buffer_),
        R"("order_id":"t-{}")"sv,  // note! the t- prefix selects client_order_id
        client_order_id);
  } else {
    fmt::format_to(std::back_inserter(encode_buffer_), R"("order_id":"{}")"sv, external_order_id);
  }
  fmt::format_to(
      std::back_inserter(encode_buffer_),
      R"(}})"
      R"(}})"
      R"(}})"sv);
  auto message = encode_buffer_;
  log::debug(R"(message="{}")"sv, message);
  log::warn(R"(DEBUG message="{}")"sv, message);
  (*connection_).send_text(message);
}

void DropCopy::check_request_queue(TraceInfo const &trace_info) {
  auto state = download_.state();
  switch (state) {
    using enum State;
    case UNDEFINED:
      break;
    case SUBSCRIBE_BALANCES:
      break;
    case GET_BALANCES:
      if (request_.balances.has_response()) {
        download_.check(trace_info, state);
      }
      break;
    case SUBSCRIBE_POSITIONS:
      break;
    case GET_POSITIONS:
      if (request_.positions.has_response()) {
        download_.check(trace_info, state);
      }
      break;
    case SUBSCRIBE_ORDERS:
      break;
    case GET_OPEN_ORDERS:
      break;
    case GET_STALE_ORDERS:
      break;
    case SUBSCRIBE_TRADES:
      break;
    case GET_TRADES:
      if (request_.trades.has_response()) {
        download_.check(trace_info, state);
      }
      break;
    case DONE:
      break;
  }
}

bool DropCopy::check_stale_orders(TraceInfo const &trace_info) {
  auto helper = [&](auto &order) {
    ++download_stale_orders_counter_;
    // XXX FIXME TODO throttle
    auto settlement_coin = shared_.get_settle_coin(order.symbol);
    get_single_order_status(trace_info, order.client_order_id, order.external_order_id, settlement_coin);
  };
  if (shared_.dispatcher.get_all_stale_orders(helper, account_.name)) {
  } else {
  }
  if (download_stale_orders_counter_) {
    log::info("Found {} new lost order(s)"sv, download_stale_orders_counter_);
    return true;
  } else {
    return false;
  }
}

void DropCopy::check_stale_orders_2(TraceInfo const &trace_info) {
  if (next_check_stale_orders_ < trace_info.origin_create_time) {
    next_check_stale_orders_ = trace_info.origin_create_time + shared_.settings.oms.stale_order_check_freq;
    check_stale_orders(trace_info);
  }
}

void DropCopy::parse(TraceInfo const &trace_info, std::string_view const &message) {
  log::debug(R"(message="{}")"sv, message);
  profile_.parse([&]() {
    auto log_message = [&]() { log::warn(R"(*** PLEASE REPORT *** message="{}")"sv, message); };
    try {
      if (!protocol::json::TradeParser::dispatch(*this, message, decode_buffer_, trace_info, shared_.settings.app.disable_strict_parsing)) {
        log_message();
      }
    } catch (...) {
      log_message();
      utils::exceptions::Unhandled::terminate();
    }
  });
}

}  // namespace gateway
}  // namespace gate_futures
}  // namespace roq
