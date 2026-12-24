# Module gameplay/loot: nhặt đồ rơi đã duyệt quanh bot, đi tới đồ rơi qua Mover.
add_library(ktmbot_gameplay_loot STATIC looter.cpp)
target_compile_features(ktmbot_gameplay_loot PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_loot PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-loot-impl-test tests/looter_test.cpp)
  target_link_libraries(ktmbot-gameplay-loot-impl-test PRIVATE ktmbot_gameplay_loot)
  # Fixture config hành vi (tests/behavior_fixture.hpp): schema và mặc định của đúng bản repo.
  target_compile_definitions(ktmbot-gameplay-loot-impl-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_loot_impl COMMAND ktmbot-gameplay-loot-impl-test)
endif()
# Tiêu chí xong của contract hái vật (Gatherer, AGENTS.md mục "Hái vật"): bật bằng -DKTMBOT_GATHER_CRITERIA=ON tới khi
# Gatherer cài xong; PR cài đặt bỏ cờ để test chạy ở mọi lần build.
option(KTMBOT_GATHER_CRITERIA "Chạy tiêu chí xong của contract hái vật" OFF)
if(BUILD_TESTING AND KTMBOT_GATHER_CRITERIA)
  add_executable(ktmbot-gameplay-loot-gather-test tests/gather_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-loot-gather-test PRIVATE ktmbot_gameplay_loot)
  target_compile_definitions(ktmbot-gameplay-loot-gather-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_loot_gather COMMAND ktmbot-gameplay-loot-gather-test)
endif()
