include(RoqAutogen)

set(TARGET_NAME ${PROJECT_NAME}-test)

set(SOURCES
    json_book_ticker.cpp
    json_contracts_ack.cpp
    json_currencies_ack.cpp
    json_futures_system.cpp
    json_message.cpp
    json_order_batch_place.cpp
    json_order_book_ack.cpp
    json_order_book_update.cpp
    json_positions.cpp
    json_subscribe.cpp
    json_tickers.cpp
    json_trade_balances.cpp
    json_trade_login.cpp
    json_trade_order_amend.cpp
    json_trade_order_cancel.cpp
    json_trade_order_cancel_cp.cpp
    json_trade_order_list.cpp
    json_trade_order_place.cpp
    json_trade_order_status.cpp
    json_trade_orders.cpp
    json_trade_positions.cpp
    json_trade_subscribe.cpp
    json_trade_trades.cpp
    json_user_trades.cpp
    json_utils.cpp
    main.cpp)

roq_gitignore(OUTPUT .gitignore SOURCES ${TARGET_NAME})

add_executable(${TARGET_NAME} ${SOURCES})

target_link_libraries(${TARGET_NAME} PRIVATE ${PROJECT_NAME}-protocol-json roq-server::roq-server Catch2::Catch2)

if(ROQ_BUILD_TYPE STREQUAL "Release")
  set_target_properties(${TARGET_NAME} PROPERTIES LINK_FLAGS_RELEASE -s)
endif()

add_test(NAME ${TARGET_NAME} COMMAND ${TARGET_NAME})
