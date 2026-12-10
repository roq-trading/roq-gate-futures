/* Copyright (c) 2017-2027, Hans Erik Thrane */

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "roq/cancel_all_orders.hpp"
#include "roq/cancel_order.hpp"
#include "roq/create_order.hpp"
#include "roq/modify_order.hpp"

#include "roq/server/oms/batch.hpp"
#include "roq/server/oms/cancel.hpp"
#include "roq/server/oms/cancel_all.hpp"
#include "roq/server/oms/create.hpp"
#include "roq/server/oms/modify.hpp"

namespace roq {
namespace gate_futures {
namespace protocol {
namespace json {

struct Encoder final {
  static std::string_view order_batch_place(
      std::string &buffer, roq::Trace<server::oms::Batch> const &, uint32_t request_id_2, std::vector<uint64_t> &order_ids);

  static std::string_view order_place(std::string &buffer, roq::Trace<server::oms::Create> const &, uint32_t request_id_2);

  static std::string_view order_amend(std::string &buffer, roq::Trace<server::oms::Modify> const &, uint32_t request_id_2);

  static std::string_view order_cancel(std::string &buffer, roq::Trace<server::oms::Cancel> const &, uint32_t request_id_2);

  static std::string_view order_cancel_cp(
      std::string &buffer, roq::Trace<server::oms::CancelAll> const &, uint32_t request_id_2, std::string_view const &symbol);
};

}  // namespace json
}  // namespace protocol
}  // namespace gate_futures
}  // namespace roq
