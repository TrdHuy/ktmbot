# Module gameplay/quest: hoạt động chính tuyến theo GameData; đi, săn, mua qua cổng Mover/Hunter/Buyer.
add_library(ktmbot_gameplay_quest STATIC main_quest.cpp daily_quest.cpp army.cpp pirate.cpp firm.cpp too_strong.cpp boss_party.cpp boss_trip.cpp)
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
  # Config server thật (KiemTheMobile#363): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-quest-pirate-real-config-test tests/pirate_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-pirate-real-config-test PRIVATE ktmbot_gameplay_quest ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_quest_pirate_real_config
           COMMAND ktmbot-gameplay-quest-pirate-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_quest_pirate_real_config PROPERTIES SKIP_RETURN_CODE 77)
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
# Tiêu chí xong của contract tự tổ đội hạ trùm chính tuyến (KiemTheMobile#318).
if(BUILD_TESTING)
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

# Tiêu chí xong của contract Thương Hội (KiemTheMobile#388, AGENTS.md mục cùng tên).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-quest-firm-criteria-test tests/firm_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-firm-criteria-test PRIVATE ktmbot_gameplay_quest)
  add_test(NAME module_gameplay_quest_firm_criteria COMMAND ktmbot-gameplay-quest-firm-criteria-test)
  add_executable(ktmbot-gameplay-quest-firm-test tests/firm_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-firm-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-firm-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_firm COMMAND ktmbot-gameplay-quest-firm-test)
endif()

# Tiêu chí xong của contract nhờ giúp, đi giúp qua chat (KiemTheMobile#468, AGENTS.md). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_HELP_CRITERIA)
  add_executable(ktmbot-gameplay-firm-help-criteria-test tests/firm_help_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-firm-help-criteria-test PRIVATE ktmbot_gameplay_quest)
  add_test(NAME module_gameplay_firm_help_criteria COMMAND ktmbot-gameplay-firm-help-criteria-test)
endif()

# Tiêu chí xong của contract Thương Hội trong Tống Kim (KiemTheMobile#466, AGENTS.md). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_FIRM_BATTLE_CRITERIA)
  add_executable(ktmbot-gameplay-firm-battle-criteria-test tests/firm_battle_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-firm-battle-criteria-test PRIVATE ktmbot_gameplay_quest)
  add_test(NAME module_gameplay_firm_battle_criteria COMMAND ktmbot-gameplay-firm-battle-criteria-test)
endif()
