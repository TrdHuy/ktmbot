# Module gameplay/quest: hoạt động chính tuyến theo GameData; đi, săn, mua qua cổng Mover/Hunter/Buyer.
add_library(ktmbot_gameplay_quest STATIC main_quest.cpp)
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
endif()
# Tiêu chí xong của contract hái vật (nhiệm vụ thu thập TaskType 7, AGENTS.md): bật bằng -DKTMBOT_GATHER_CRITERIA=ON tới
# khi quest cài xong; PR cài đặt bỏ cờ để test chạy ở mọi lần build.
option(KTMBOT_GATHER_CRITERIA "Chạy tiêu chí xong của contract hái vật" OFF)
if(BUILD_TESTING AND KTMBOT_GATHER_CRITERIA)
  add_executable(ktmbot-gameplay-quest-gather-test tests/gather_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-gather-test PRIVATE ktmbot_gameplay_quest)
  target_compile_definitions(ktmbot-gameplay-quest-gather-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_quest_gather COMMAND ktmbot-gameplay-quest-gather-test)
endif()
