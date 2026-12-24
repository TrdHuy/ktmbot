# Module gameplay/economy: mua bán ở NPC, mặc/bán/cường hóa trang bị, chế đồ (B4), ví, túi, báo giá chế tạo.
add_library(ktmbot_gameplay_economy STATIC buyer.cpp outfitter.cpp crafter.cpp rules.cpp)
target_compile_features(ktmbot_gameplay_economy PUBLIC cxx_std_20)
target_include_directories(ktmbot_gameplay_economy PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_gameplay_economy PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_ktmbot_gameplay_test(b4_transactions tests/transactions_test.cpp)
  add_ktmbot_gameplay_test(b4_core_headers tests/core_headers_test.cpp)
  add_ktmbot_gameplay_test(b4_quest_purchase tests/quest_purchase_test.cpp)
  add_executable(ktmbot-gameplay-economy-impl-test tests/buyer_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-impl-test PRIVATE ktmbot_gameplay_economy)
  add_test(NAME module_gameplay_economy_impl COMMAND ktmbot-gameplay-economy-impl-test)
  add_executable(ktmbot-gameplay-economy-outfitter-test tests/outfitter_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-outfitter-test PRIVATE ktmbot_gameplay_economy)
  add_test(NAME module_gameplay_economy_outfitter COMMAND ktmbot-gameplay-economy-outfitter-test)
  add_executable(ktmbot-gameplay-economy-crafter-test tests/crafter_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-crafter-test PRIVATE ktmbot_gameplay_economy)
  add_test(NAME module_gameplay_economy_crafter COMMAND ktmbot-gameplay-economy-crafter-test)
  # Config hành vi của test dựng từ schema và mặc định thật (tests/behavior_fixture.hpp).
  foreach(t ktmbot-gameplay-economy-impl-test ktmbot-gameplay-economy-outfitter-test ktmbot-gameplay-economy-crafter-test)
    target_compile_definitions(${t} PRIVATE
      KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
      KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  endforeach()
  # Tiêu chí xong của contract B4 (quy tắc thuần trong contract/economy.hpp): đã có cài đặt nên chạy ở mọi lần build.
  add_executable(ktmbot-gameplay-economy-b4-criteria-test tests/b4_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-b4-criteria-test PRIVATE ktmbot_gameplay_economy)
  add_test(NAME module_gameplay_economy_b4_criteria COMMAND ktmbot-gameplay-economy-b4-criteria-test)
endif()
