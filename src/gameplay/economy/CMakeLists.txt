# Module gameplay/economy: mua bán ở NPC, mặc/bán/cường hóa trang bị, chế đồ (B4), ví, túi, báo giá chế tạo.
add_library(ktmbot_gameplay_economy STATIC buyer.cpp outfitter.cpp crafter.cpp rules.cpp)
target_compile_features(ktmbot_gameplay_economy PUBLIC cxx_std_20)
target_include_directories(ktmbot_gameplay_economy PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_gameplay_economy PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_ktmbot_gameplay_test(b4_transactions tests/transactions_test.cpp)
  add_ktmbot_gameplay_test(b4_core_headers tests/core_headers_test.cpp)
  add_ktmbot_gameplay_test(b4_quest_purchase tests/quest_purchase_test.cpp)
  target_link_libraries(ktmbot-b4_quest_purchase-test PRIVATE ktmbot_gameplay_economy)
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
# Tiêu chí xong của contract trang-bi-theo-cap (AGENTS.md mục "Trang bị theo cấp"): đã có cài đặt nên chạy ở mọi lần
# build (PR cài đặt đã bỏ cờ KTMBOT_GEAR_CRITERIA).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-economy-gear-criteria-test tests/gear_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-gear-criteria-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-gear-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_gear_criteria COMMAND ktmbot-gameplay-economy-gear-criteria-test)
  # Config server thật: chạy với -DKTMBOT_SERVER_CONFIG=<resources/Config>; không đặt thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-economy-gear-real-config-test tests/gear_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-gear-real-config-test PRIVATE ktmbot_gameplay_economy ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_economy_gear_real_config
           COMMAND ktmbot-gameplay-economy-gear-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_economy_gear_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tiêu chí xong của contract do-danh-vong (AGENTS.md mục "Đồ danh vọng"). Đã cài đặt, đã bỏ cờ.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-economy-repute-criteria-test tests/repute_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-repute-criteria-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-repute-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_repute_criteria COMMAND ktmbot-gameplay-economy-repute-criteria-test)
  add_executable(ktmbot-gameplay-economy-repute-real-config-test tests/repute_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-repute-real-config-test PRIVATE ktmbot_gameplay_economy ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_economy_repute_real_config
           COMMAND ktmbot-gameplay-economy-repute-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_economy_repute_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tiêu chí của contract số lần thử mặc, tháo, bán (KiemTheMobile#277).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-economy-try-criteria-test tests/try_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-try-criteria-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-try-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_try_criteria COMMAND ktmbot-gameplay-economy-try-criteria-test)
endif()
# Tiêu chí xong của contract thú cưỡi (KiemTheMobile#287).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-economy-mount-test tests/mount_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-mount-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-mount-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_mount COMMAND ktmbot-gameplay-economy-mount-test)
  # Ngựa chưa đủ tiền không chiếm tiền mua gom.
  add_executable(ktmbot-gameplay-economy-mount-budget-test tests/mount_budget_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-mount-budget-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-mount-budget-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_mount_budget COMMAND ktmbot-gameplay-economy-mount-budget-test)
endif()
# Tiêu chí của contract mua gom ở cửa hàng đang đứng (KiemTheMobile#243): chạy ở mọi lần build
# (PR cài đặt đã bỏ cờ KTMBOT_SHOP_TRIP_CRITERIA).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-economy-shop-trip-criteria-test tests/shop_trip_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-shop-trip-criteria-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-shop-trip-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_shop_trip_criteria COMMAND ktmbot-gameplay-economy-shop-trip-criteria-test)
endif()
# Tiêu chí xong của contract luyện nghề, chế đồ Nghĩa Quân (KiemTheMobile#331, AGENTS.md mục cùng tên) và test luồng gói tin.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-economy-craft-flow-test tests/craft_flow_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-craft-flow-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-craft-flow-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_craft_flow COMMAND ktmbot-gameplay-economy-craft-flow-test)
  add_executable(ktmbot-gameplay-economy-craft-criteria-test tests/craft_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-craft-criteria-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-craft-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_craft_criteria COMMAND ktmbot-gameplay-economy-craft-criteria-test)
endif()
# Tiêu chí của contract ghép Huyền Tinh (KiemTheMobile#380, AGENTS.md mục cùng tên) và test với server giả ghép như thật.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-economy-compose-criteria-test tests/compose_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-compose-criteria-test PRIVATE ktmbot_gameplay_economy)
  target_compile_definitions(ktmbot-gameplay-economy-compose-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_compose_criteria COMMAND ktmbot-gameplay-economy-compose-criteria-test)
  add_executable(ktmbot-gameplay-economy-compose-flow-test tests/compose_flow_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-compose-flow-test PRIVATE ktmbot_gameplay_economy ktmbot_lib_gametypes)
  target_compile_definitions(ktmbot-gameplay-economy-compose-flow-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_economy_compose_flow COMMAND ktmbot-gameplay-economy-compose-flow-test)
  # Cùng luồng trên config server thật (tham số hoặc KTMBOT_SERVER_CONFIG); không có thì bỏ qua (mã 77).
  add_test(NAME module_gameplay_economy_compose_real_config
           COMMAND ktmbot-gameplay-economy-compose-flow-test real ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_economy_compose_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()

# Tiêu chí xong của contract Thương Hội (KiemTheMobile#388, AGENTS.md mục "Giữ đồ cho Thương Hội"). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_FIRM_CRITERIA)
  add_executable(ktmbot-gameplay-economy-firm-reserve-test tests/firm_reserve_test.cpp)
  target_link_libraries(ktmbot-gameplay-economy-firm-reserve-test PRIVATE ktmbot_gameplay_economy)
  add_test(NAME module_gameplay_economy_firm_reserve COMMAND ktmbot-gameplay-economy-firm-reserve-test)
endif()
