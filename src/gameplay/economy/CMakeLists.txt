# Module gameplay/economy: mua bán ở NPC, ví, túi, báo giá chế tạo.
add_library(ktmbot_gameplay_economy STATIC buyer.cpp b4_pending.cpp)  # b4_pending.cpp: TẠM, xóa khi ghép PR economy B4
target_compile_features(ktmbot_gameplay_economy PUBLIC cxx_std_20)
target_include_directories(ktmbot_gameplay_economy PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_gameplay_economy PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_ktmbot_gameplay_test(b4_transactions tests/transactions_test.cpp)
  add_ktmbot_gameplay_test(b4_core_headers tests/core_headers_test.cpp)
  add_ktmbot_gameplay_test(b4_quest_purchase tests/quest_purchase_test.cpp)
endif()
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-economy-impl-test tests/buyer_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-impl-test PRIVATE ktmbot_gameplay_economy)
  add_test(NAME module_gameplay_economy_impl COMMAND ktmbot-gameplay-economy-impl-test)
endif()
# Tiêu chí xong của contract B4 (quy tắc thuần trong contract/economy.hpp). Tắt mặc định vì chưa có cài đặt;
# PR cài đặt bỏ điều kiện KTMBOT_B4_CRITERIA để test chạy ở mọi lần build.
option(KTMBOT_B4_CRITERIA "Build và chạy test tiêu chí xong của contract B4" OFF)
if(BUILD_TESTING AND KTMBOT_B4_CRITERIA)
  add_executable(ktmbot-gameplay-economy-b4-criteria-test tests/b4_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-b4-criteria-test PRIVATE ktmbot_gameplay_economy)
  add_test(NAME module_gameplay_economy_b4_criteria COMMAND ktmbot-gameplay-economy-b4-criteria-test)
endif()
