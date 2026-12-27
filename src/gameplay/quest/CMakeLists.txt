# Module gameplay/quest: hoạt động chính tuyến theo GameData; đi, săn, mua qua cổng Mover/Hunter/Buyer.
add_library(ktmbot_gameplay_quest STATIC main_quest.cpp daily_quest.cpp army.cpp pirate.cpp too_strong.cpp)
target_compile_features(ktmbot_gameplay_quest PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_quest PUBLIC ktmcore::ktmcore OpenSSL::Crypto)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-quest-impl-test tests/main_quest_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-impl-test PRIVATE ktmbot_gameplay_quest)
  # Fixture config hành vi (tests/behavior_fixture.hpp): schema và mặc định của đúng bản repo.
  target_compile_definitions(ktmbot-gameplay-quest-impl-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_impl COMMAND ktmbot-gameplay-quest-impl-test)
  # Tiêu chí xong của contract B5 (Nghĩa Quân, AGENTS.md): chạy ở mọi lần build (PR cài đặt đã bỏ cờ KTMBOT_B5_CRITERIA).
  add_executable(ktmbot-gameplay-quest-army-test tests/army_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-army-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-army-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_army_criteria COMMAND ktmbot-gameplay-quest-army-test)
endif()
# Tiêu chí xong của contract hái vật (nhiệm vụ thu thập TaskType 7, AGENTS.md).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-quest-gather-test tests/gather_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-gather-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-gather-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_gather COMMAND ktmbot-gameplay-quest-gather-test)
endif()
# Tiêu chí xong của contract dùng vật phẩm tại chỗ (TaskType 4, AGENTS.md): chạy ở mọi lần build (PR cài đặt đã bỏ cờ
# KTMBOT_USE_ITEM_CRITERIA).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-quest-use-item-test tests/use_item_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-use-item-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-use-item-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_use_item COMMAND ktmbot-gameplay-quest-use-item-test)
  # Config server thật: chạy với -DKTMBOT_SERVER_CONFIG=<resources/Config>; không đặt thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-quest-use-item-real-config-test tests/use_item_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-use-item-real-config-test PRIVATE ktmbot_gameplay_quest ktmbot_lib_gametypes)
  target_compile_definitions(ktmbot-gameplay-quest-use-item-real-config-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_use_item_real_config
           COMMAND ktmbot-gameplay-quest-use-item-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_quest_use_item_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tiêu chí xong của contract Hải Tặc (AGENTS.md).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-quest-pirate-test tests/pirate_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-pirate-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-pirate-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_pirate_criteria COMMAND ktmbot-gameplay-quest-pirate-test)
endif()
# Tiêu chí xong của contract tối đa bao lâu một con quái (KiemTheMobile#298).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-quest-too-strong-test tests/too_strong_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-too-strong-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-too-strong-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_too_strong COMMAND ktmbot-gameplay-quest-too-strong-test)
endif()
# Phần của contract thua một lần thì đổi hướng (KiemTheMobile#308) nằm trong too_strong_criteria_test.cpp; PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_DEFEAT_CRITERIA)
  target_compile_definitions(ktmbot-gameplay-quest-too-strong-test PRIVATE KTMBOT_DEFEAT_CRITERIA)
endif()
# Tiêu chí xong của contract tự tổ đội hạ trùm chính tuyến (KiemTheMobile#318). Bật bằng KTMBOT_BOSS_PARTY_CRITERIA; PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_BOSS_PARTY_CRITERIA)
  add_executable(ktmbot-gameplay-quest-boss-party-test tests/boss_party_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-boss-party-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-boss-party-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_boss_party COMMAND ktmbot-gameplay-quest-boss-party-test)
endif()
# Nhường chỗ khi chưa có việc (KiemTheMobile#316).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-quest-idle-test tests/idle_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-idle-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-idle-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_idle COMMAND ktmbot-gameplay-quest-idle-test)
endif()
# Tiêu chí xong của contract hủy nhiệm vụ Nghĩa Quân không làm được (KiemTheMobile#327): các ca thêm trong army_criteria_test.cpp. Bật bằng
# KTMBOT_ARMY_CANCEL_CRITERIA; PR cài đặt bỏ cờ và gộp vào module_gameplay_quest_army_criteria.
if(BUILD_TESTING AND KTMBOT_ARMY_CANCEL_CRITERIA)
  add_executable(ktmbot-gameplay-quest-army-cancel-test tests/army_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-army-cancel-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-army-cancel-test PRIVATE KTMBOT_ARMY_CANCEL_CRITERIA
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_army_cancel COMMAND ktmbot-gameplay-quest-army-cancel-test)
endif()
