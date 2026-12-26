# Module gameplay/combat: đánh quái bằng kỹ năng phái đã học (attack_skills) rồi đòn thường, đi lại qua Mover.
add_library(ktmbot_gameplay_combat STATIC hunter.cpp skills.cpp)
target_compile_features(ktmbot_gameplay_combat PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_combat PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-impl-test tests/hunter_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-impl-test PRIVATE ktmbot_gameplay_combat)
  # Fixture config hành vi (tests/behavior_fixture.hpp): schema và mặc định của đúng bản repo.
  target_compile_definitions(ktmbot-gameplay-combat-impl-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_impl COMMAND ktmbot-gameplay-combat-impl-test)
  # Tiêu chí xong của contract B4 (quy tắc thuần trong contract/combat.hpp), chạy ở mọi lần build.
  add_executable(ktmbot-gameplay-combat-b4-criteria-test tests/b4_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-b4-criteria-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_b4_criteria COMMAND ktmbot-gameplay-combat-b4-criteria-test)
  # Tiêu chí xong của contract nội lực (chạy ở mọi lần build).
  add_executable(ktmbot-gameplay-combat-mana-criteria-test tests/mana_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-mana-criteria-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-mana-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_mana_criteria COMMAND ktmbot-gameplay-combat-mana-criteria-test)
endif()
# Tiêu chí xong của contract luôn ở trong game.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-in-game-criteria-test tests/in_game_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-in-game-criteria-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-in-game-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_in_game_criteria COMMAND ktmbot-gameplay-combat-in-game-criteria-test)
endif()
# Tiêu chí xong của contract quái chắn đòn (KiemTheMobile#276): PR cài đặt bỏ cờ.
option(KTMBOT_BLOCKED_CRITERIA "Chạy tiêu chí contract quái chắn đòn" OFF)
if(BUILD_TESTING AND KTMBOT_BLOCKED_CRITERIA)
  add_executable(ktmbot-gameplay-combat-blocked-criteria-test tests/blocked_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-blocked-criteria-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-blocked-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_blocked_criteria COMMAND ktmbot-gameplay-combat-blocked-criteria-test)
endif()
