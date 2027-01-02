# Module gameplay/combat: đánh quái bằng kỹ năng phái đã học (attack_skills) rồi đòn thường, đi lại qua Mover.
add_library(ktmbot_gameplay_combat STATIC blast.cpp duel.cpp hunter.cpp kill_time.cpp skills.cpp)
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
# Tiêu chí xong của contract quái chắn đòn (KiemTheMobile#276).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-blocked-criteria-test tests/blocked_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-blocked-criteria-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-blocked-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_blocked_criteria COMMAND ktmbot-gameplay-combat-blocked-criteria-test)
endif()
# Chiêu xông bị con khác hứng đòn (KiemTheMobile#276).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-dash-blocked-test tests/dash_blocked_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-dash-blocked-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-dash-blocked-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_dash_blocked COMMAND ktmbot-gameplay-combat-dash-blocked-test)
endif()
# Tiêu chí xong của contract Hải Tặc (HuntGoal::special). Chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-pirate-criteria-test tests/pirate_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-pirate-criteria-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-pirate-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_pirate_criteria COMMAND ktmbot-gameplay-combat-pirate-criteria-test)
  # Config server thật (KiemTheMobile#363): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua (mã 77).
  # KiemTheMobile#387: HuntGoal::areas và boss_rate.
  add_executable(ktmbot-gameplay-combat-ground-test tests/ground_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-ground-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-ground-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_ground COMMAND ktmbot-gameplay-combat-ground-test)
  # Config server thật (KiemTheMobile#363): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-combat-pirate-real-config-test tests/pirate_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-pirate-real-config-test PRIVATE ktmbot_gameplay_combat ktmbot_lib_gametypes)
  target_compile_definitions(ktmbot-gameplay-combat-pirate-real-config-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_pirate_real_config
           COMMAND ktmbot-gameplay-combat-pirate-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_combat_pirate_real_config PROPERTIES SKIP_RETURN_CODE 77)
  add_executable(ktmbot-gameplay-combat-ground-real-config-test tests/ground_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-ground-real-config-test PRIVATE ktmbot_gameplay_combat ktmbot_lib_gametypes)
  target_compile_definitions(ktmbot-gameplay-combat-ground-real-config-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_ground_real_config
           COMMAND ktmbot-gameplay-combat-ground-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_combat_ground_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tiêu chí xong của contract thú cưỡi (KiemTheMobile#287).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-mount-test tests/mount_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-mount-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-mount-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_mount COMMAND ktmbot-gameplay-combat-mount-test)
endif()
# Bãi trống thì tìm quái đi lạc (KiemTheMobile#297).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-search-test tests/search_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-search-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-search-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_search COMMAND ktmbot-gameplay-combat-search-test)
endif()
# Chọn bãi tránh quái tự đánh (KiemTheMobile#308).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-avoid-test tests/avoid_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-avoid-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-avoid-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_avoid COMMAND ktmbot-gameplay-combat-avoid-test)
  # Config server thật: chạy với -DKTMBOT_SERVER_CONFIG=<resources/Config>; không đặt thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-combat-avoid-real-config-test tests/avoid_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-avoid-real-config-test PRIVATE ktmbot_gameplay_combat ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_combat_avoid_real_config
           COMMAND ktmbot-gameplay-combat-avoid-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_combat_avoid_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Vào tầm chiêu chính, xuống ngựa trước khi áp sát, chen đòn khi chiêu chính hồi (KiemTheMobile#308).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-main-skill-test tests/main_skill_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-main-skill-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-main-skill-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_main_skill COMMAND ktmbot-gameplay-combat-main-skill-test)
endif()
# Tiêu chí xong của contract tối đa bao lâu một con quái (KiemTheMobile#298).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-kill-time-test tests/kill_time_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-kill-time-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-kill-time-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_kill_time COMMAND ktmbot-gameplay-combat-kill-time-test)
  # Cùng luật với quái hồi máu theo nhịp server, sát thương thất thường, nghỉ giữa trận, Tinh Anh.
  add_executable(ktmbot-gameplay-combat-kill-time-sim-test tests/kill_time_sim_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-kill-time-sim-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-kill-time-sim-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_kill_time_sim COMMAND ktmbot-gameplay-combat-kill-time-sim-test)
endif()
# Farm trong một bãi: area, elite, tally (KiemTheMobile#331).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-area-test tests/area_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-area-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-area-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_area COMMAND ktmbot-gameplay-combat-area-test)
endif()
# Tiêu chí xong của contract dùng hết chiêu đã học (KiemTheMobile#336), và chạy cả Hunter với server giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-skill-use-criteria-test tests/skill_use_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-skill-use-criteria-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_skill_use_criteria COMMAND ktmbot-gameplay-combat-skill-use-criteria-test)
  add_executable(ktmbot-gameplay-combat-skill-use-sim-test tests/skill_use_sim_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-skill-use-sim-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-skill-use-sim-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_skill_use_sim COMMAND ktmbot-gameplay-combat-skill-use-sim-test)
  # Config server thật: chạy với -DKTMBOT_SERVER_CONFIG=<resources/Config>; không đặt thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-combat-skill-use-real-config-test tests/skill_use_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-skill-use-real-config-test PRIVATE ktmbot_gameplay_combat ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_combat_skill_use_real_config
           COMMAND ktmbot-gameplay-combat-skill-use-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_combat_skill_use_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tiêu chí xong của contract thua một lần thì đổi hướng (KiemTheMobile#308).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-defeat-test tests/defeat_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-defeat-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-defeat-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_defeat COMMAND ktmbot-gameplay-combat-defeat-test)
endif()
# Tiêu chí xong của contract bảng kỹ năng (KiemTheMobile#340).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-skill-panel-criteria-test tests/skill_panel_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-skill-panel-criteria-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_skill_panel_criteria COMMAND ktmbot-gameplay-combat-skill-panel-criteria-test)
  add_executable(ktmbot-gameplay-combat-skill-panel-sim-test tests/skill_panel_sim_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-skill-panel-sim-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-skill-panel-sim-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_skill_panel_sim COMMAND ktmbot-gameplay-combat-skill-panel-sim-test)
endif()
# Tiêu chí xong của contract chiêu chỉ để người chơi bấm (KiemTheMobile#336).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-player-skills-test tests/player_skills_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-player-skills-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-player-skills-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_player_skills COMMAND ktmbot-gameplay-combat-player-skills-test)
  # Hunter với server giả: không cài đặt nào của người quản lý làm bot ra các chiêu này.
  add_executable(ktmbot-gameplay-combat-player-skills-sim-test tests/player_skills_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-player-skills-sim-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-player-skills-sim-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_player_skills_sim COMMAND ktmbot-gameplay-combat-player-skills-sim-test)
  # Config server thật: chiêu chỉ để người chơi bấm không trùng chiêu bot ra, và in thanh của từng nhánh; không đặt config thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-combat-player-skills-real-config-test tests/player_skills_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-player-skills-real-config-test PRIVATE ktmbot_gameplay_combat ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_combat_player_skills_real_config
           COMMAND ktmbot-gameplay-combat-player-skills-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_combat_player_skills_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tiêu chí xong của contract đánh người (KiemTheMobile#390, AGENTS.md mục "Đánh người"), chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-duel-criteria-test tests/duel_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-duel-criteria-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_duel_criteria COMMAND ktmbot-gameplay-combat-duel-criteria-test)
  add_executable(ktmbot-gameplay-combat-duel-test tests/duel_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-duel-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-duel-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_duel COMMAND ktmbot-gameplay-combat-duel-test)
endif()
# Tiêu chí xong của contract ô chính trên thanh kỹ năng (KiemTheMobile#414, AGENTS.md mục cùng tên), chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-main-slot-criteria-test tests/main_slot_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-main-slot-criteria-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_main_slot_criteria COMMAND ktmbot-gameplay-combat-main-slot-criteria-test)
endif()
# Tiêu chí xong của contract Thiên Võ Đường (KiemTheMobile#517).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-dojo-criteria-test tests/dojo_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-dojo-criteria-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_dojo_criteria COMMAND ktmbot-gameplay-combat-dojo-criteria-test)
endif()
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-blast-test tests/blast_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-blast-test PRIVATE ktmbot_gameplay_combat)
  target_compile_definitions(ktmbot-gameplay-combat-blast-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_combat_blast COMMAND ktmbot-gameplay-combat-blast-test)
endif()
