/* Copyright (c) 2017-2026, Hans Erik Thrane */

#include <catch2/catch_all.hpp>

#include "trade_parser_tester.hpp"

using namespace roq;
using namespace roq::gate_futures;

using namespace std::literals;
using namespace std::chrono_literals;

using namespace Catch::literals;

using value_type = protocol::json::TradeOrderBatchPlace;

// note! we don't want to process this message -- it has ack==true
/*
TEST_CASE("received", "[json_order_batch_place]") {
  auto message = R"({)"
                 R"("header":{)"
                 R"("response_time":"1796534187055",)"
                 R"("status":"200",)"
                 R"("channel":"futures.order_batch_place",)"
                 R"("event":"api",)"
                 R"("client_id":"1.2.3.4-0xc330bfa808",)"
                 R"("conn_id":"45d3fbbab9b7f058",)"
                 R"("conn_trace_id":"c1ab9fc1f3e05e277d0a7dc53a509948",)"
                 R"("trace_id":"b140ef5e182c19b6c15d7afc0075f6d4",)"
                 R"("x_in_time":1796534187055330,)"
                 R"("x_out_time":1796534187055536,)"
                 R"("x_gate_ratelimit_requests_remain":98,)"
                 R"("x_gate_ratelimit_limit":100,)"
                 R"("x_gate_ratelimit_reset_timestamp":1796534187055)"
                 R"(},)"
                 R"("data":{)"
                 R"("result":{)"
                 R"("req_id":"TAgCAQAAAAAAAAAAAAAA",)"
                 R"("req_param":[{)"
                 R"("contract":"SOL_USDT",)"
                 R"("size":1,)"
                 R"("iceberg":0,)"
                 R"("price":"50.00",)"
                 R"("close":false,)"
                 R"("reduce_only":false,)"
                 R"("tif":"gtc",)"
                 R"("text":"t-KggCbBwxqo0AAQAAAAAA")"
                 R"(},{)"
                 R"("contract":"SOL_USDT",)"
                 R"("size":1,)"
                 R"("iceberg":0,)"
                 R"("price":"50.00",)"
                 R"("close":false,)"
                 R"("reduce_only":false,)"
                 R"("tif":"gtc",)"
                 R"("text":"t-KwgCbRwxqo0AAQAAAAAA")"
                 R"(})"
                 R"(])"
                 R"(})"
                 R"(},)"
                 R"("request_id":"TAgCAQAAAAAAAAAAAAAA",)"
                 R"("ack":true)"
                 R"(})";
  auto helper = [](value_type const &) { FAIL(); };
  TradeParserTester<value_type>::dispatch(helper, message, 8192, 1);
}
*/

TEST_CASE("processed", "[json_order_batch_place]") {
  auto message = R"({)"
                 R"("header":{)"
                 R"("response_time":"1796533268244",)"
                 R"("status":"200",)"
                 R"("channel":"futures.order_batch_place",)"
                 R"("event":"api",)"
                 R"("client_id":"1.2.3.4-0xc1f5827808",)"
                 R"("conn_id":"0509fae7bab808bc",)"
                 R"("conn_trace_id":"82b41e232b33ddf0a8824a872b8cd79f",)"
                 R"("trace_id":"83598ffb2c115e45a0ed67a562f463b2",)"
                 R"("x_in_time":1796533268234730,)"
                 R"("x_out_time":1796533268244351,)"
                 R"("x_gate_ratelimit_requests_remain":98,)"
                 R"("x_gate_ratelimit_limit":100,)"
                 R"("x_gate_ratelimit_reset_timestamp":1796533268244)"
                 R"(},)"
                 R"("data":{)"
                 R"("result":[{)"
                 R"("succeeded":true,)"
                 R"("id":168322045963947511,)"
                 R"("user":51007317,)"
                 R"("create_time":1796533268.239,)"
                 R"("status":"open",)"
                 R"("contract":"SOL_USDT",)"
                 R"("price":"50",)"
                 R"("tif":"gtc",)"
                 R"("fill_price":"0",)"
                 R"("text":"t-CggCSI6kqY0AAQAAAAAA",)"
                 R"("tkfr":"0.0003",)"
                 R"("mkfr":"0.0001",)"
                 R"("stp_act":"-",)"
                 R"("market_order_slip_ratio":"0",)"
                 R"("left":1,)"
                 R"("size":1)"
                 R"(},{)"
                 R"("succeeded":true,)"
                 R"("id":168322045963947512,)"
                 R"("user":51007317,)"
                 R"("create_time":1796533268.239,)"
                 R"("status":"open",)"
                 R"("contract":"SOL_USDT",)"
                 R"("price":"50",)"
                 R"("tif":"gtc",)"
                 R"("fill_price":"0",)"
                 R"("text":"t-CwgCSY6kqY0AAQAAAAAA",)"
                 R"("tkfr":"0.0003",)"
                 R"("mkfr":"0.0001",)"
                 R"("stp_act":"-",)"
                 R"("market_order_slip_ratio":"0",)"
                 R"("left":1,)"
                 R"("size":1)"
                 R"(})"
                 R"(])"
                 R"(},)"
                 R"("request_id":"TAgCAQAAAAAAAAAAAAAA")"
                 R"(})";
  auto helper = [](value_type const &obj) {
    auto &data = obj.data;
    auto &result = data.result;
    REQUIRE(std::size(result) == 2);
  };
  TradeParserTester<value_type>::dispatch(helper, message, 8192, 1);
}

TEST_CASE("bad_good", "[json_order_batch_place]") {
  auto message = R"({)"
                 R"("header":{)"
                 R"("response_time":"1796535568736",)"
                 R"("status":"200",)"
                 R"("channel":"futures.order_batch_place",)"
                 R"("event":"api",)"
                 R"("client_id":"1.2.3.4-0xc1502a5c08",)"
                 R"("conn_id":"e1c036a1374f8b0b",)"
                 R"("conn_trace_id":"9ed080dd7a1989eb5a5e342a047650c5",)"
                 R"("trace_id":"94ef0792d8fb4105829355c24924b224",)"
                 R"("x_in_time":1796535568735367,)"
                 R"("x_out_time":1796535568736738,)"
                 R"("x_gate_ratelimit_requests_remain":98,)"
                 R"("x_gate_ratelimit_limit":100,)"
                 R"("x_gate_ratelimit_reset_timestamp":1796535568736},)"
                 R"("data":{)"
                 R"("result":[{)"
                 R"("label":"INVALID_PARAM_VALUE")"
                 R"(},{)"
                 R"("succeeded":true,)"
                 R"("id":168322045964376732,)"
                 R"("user":51007317,)"
                 R"("create_time":1796535568.736,)"
                 R"("status":"open",)"
                 R"("contract":"SOL_USDT",)"
                 R"("price":"50",)"
                 R"("tif":"gtc",)"
                 R"("fill_price":"0",)"
                 R"("text":"t-UggCcksBq40AAQAAAAAA",)"
                 R"("tkfr":"0.0003",)"
                 R"("mkfr":"0.0001",)"
                 R"("stp_act":"-",)"
                 R"("market_order_slip_ratio":"0",)"
                 R"("left":1,)"
                 R"("size":1)"
                 R"(})"
                 R"(])"
                 R"(},)"
                 R"("request_id":"TwgCAgAAAAAAAAAAAAAA")"
                 R"(})";
  auto helper = [](value_type const &obj) {
    auto &data = obj.data;
    auto &result = data.result;
    REQUIRE(std::size(result) == 2);
  };
  TradeParserTester<value_type>::dispatch(helper, message, 8192, 1);
}
