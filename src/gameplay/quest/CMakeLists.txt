# Module gameplay/quest: hoạt động chính tuyến theo GameData; đi, săn, mua qua cổng Mover/Hunter/Buyer.
add_library(ktmbot_gameplay_quest STATIC main_quest.cpp army.cpp)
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
