# Module gameplay/activities: luật chọn hoạt động và điều kiện tham gia.
add_library(ktmbot_gameplay_activities STATIC choose_activity.cpp dojo.cpp dojo_rules.cpp emperor_tomb.cpp emperor_tomb_rules.cpp faction_battle.cpp family_fuben.cpp military_camp.cpp military_camp_rules.cpp gifts.cpp guild_war.cpp guild_war_rules.cpp help.cpp lantern.cpp mail_box.cpp song_jin.cpp train.cpp xoyo.cpp xoyo_rules.cpp you_long.cpp you_long_rules.cpp mi_jing.cpp bai_hu_tang.cpp)
target_compile_features(ktmbot_gameplay_activities PUBLIC cxx_std_20)
target_include_directories(ktmbot_gameplay_activities PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_gameplay_activities PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_ktmbot_gameplay_test(b5_eligibility tests/eligibility_test.cpp)
endif()
# Tiêu chí xong của contract farm quái (KiemTheMobile#331, AGENTS.md mục "Farm quái"): hàm thuần, rồi hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-train-criteria-test tests/train_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-train-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_train_criteria COMMAND ktmbot-gameplay-train-criteria-test)
  add_executable(ktmbot-gameplay-train-test tests/train_test.cpp)
  target_link_libraries(ktmbot-gameplay-train-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-train-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_train COMMAND ktmbot-gameplay-train-test)
endif()
# Tiêu chí xong của contract nhận quà hằng ngày (KiemTheMobile#386, AGENTS.md mục cùng tên), rồi phần nhật ký, chết, đổi map, log.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-gifts-criteria-test tests/gifts_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-gifts-criteria-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-gifts-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_gifts_criteria COMMAND ktmbot-gameplay-gifts-criteria-test)
  add_executable(ktmbot-gameplay-gifts-test tests/gifts_test.cpp)
  target_link_libraries(ktmbot-gameplay-gifts-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-gifts-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_gifts COMMAND ktmbot-gameplay-gifts-test)
endif()
# Tiêu chí xong của contract Tiêu Dao Cốc (KiemTheMobile#387, AGENTS.md mục cùng tên): hàm thuần, rồi hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-xoyo-criteria-test tests/xoyo_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-xoyo-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_xoyo_criteria COMMAND ktmbot-gameplay-xoyo-criteria-test)
  add_executable(ktmbot-gameplay-xoyo-test tests/xoyo_test.cpp)
  target_link_libraries(ktmbot-gameplay-xoyo-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-xoyo-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_xoyo COMMAND ktmbot-gameplay-xoyo-test)
endif()
# Du Long Các (KiemTheMobile#389, AGENTS.md mục cùng tên).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-you-long-criteria-test tests/you_long_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-you-long-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_you_long_criteria COMMAND ktmbot-gameplay-you-long-criteria-test)
  add_executable(ktmbot-gameplay-you-long-test tests/you_long_test.cpp)
  target_link_libraries(ktmbot-gameplay-you-long-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-you-long-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_you_long COMMAND ktmbot-gameplay-you-long-test)
endif()
# Tiêu chí xong của contract Bí Cảnh (KiemTheMobile#392, AGENTS.md mục cùng tên): hàm thuần, rồi hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-mi-jing-criteria-test tests/mi_jing_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-mi-jing-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_mi_jing_criteria COMMAND ktmbot-gameplay-mi-jing-criteria-test)
  add_executable(ktmbot-gameplay-mi-jing-test tests/mi_jing_test.cpp)
  target_link_libraries(ktmbot-gameplay-mi-jing-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-mi-jing-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_mi_jing COMMAND ktmbot-gameplay-mi-jing-test)
endif()
# Tiêu chí xong của contract Bạch Hổ Đường (KiemTheMobile#394, AGENTS.md mục cùng tên): hàm thuần, rồi hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-bai-hu-tang-criteria-test tests/bai_hu_tang_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-bai-hu-tang-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_bai_hu_tang_criteria COMMAND ktmbot-gameplay-bai-hu-tang-criteria-test)
  add_executable(ktmbot-gameplay-bai-hu-tang-test tests/bai_hu_tang_test.cpp)
  target_link_libraries(ktmbot-gameplay-bai-hu-tang-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-bai-hu-tang-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_bai_hu_tang COMMAND ktmbot-gameplay-bai-hu-tang-test)
endif()

# Tiêu chí xong của contract Tống Kim (KiemTheMobile#390, AGENTS.md mục cùng tên).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-song-jin-criteria-test tests/song_jin_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-song-jin-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_song_jin_criteria COMMAND ktmbot-gameplay-song-jin-criteria-test)
  add_executable(ktmbot-gameplay-song-jin-test tests/song_jin_test.cpp)
  target_link_libraries(ktmbot-gameplay-song-jin-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-song-jin-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_song_jin COMMAND ktmbot-gameplay-song-jin-test)
endif()

# Tiêu chí xong của contract Thi đấu môn phái (KiemTheMobile#391, AGENTS.md mục cùng tên).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-faction-battle-criteria-test tests/faction_battle_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-faction-battle-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_faction_battle_criteria COMMAND ktmbot-gameplay-faction-battle-criteria-test)
  add_executable(ktmbot-gameplay-faction-battle-test tests/faction_battle_test.cpp)
  target_link_libraries(ktmbot-gameplay-faction-battle-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-faction-battle-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_faction_battle COMMAND ktmbot-gameplay-faction-battle-test)
endif()

# Tiêu chí xong của contract Đoán hoa đăng (KiemTheMobile#393, AGENTS.md mục cùng tên). Hàm thuần, rồi hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-lantern-criteria-test tests/lantern_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-lantern-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_lantern_criteria COMMAND ktmbot-gameplay-lantern-criteria-test)
  add_executable(ktmbot-gameplay-lantern-test tests/lantern_test.cpp)
  target_link_libraries(ktmbot-gameplay-lantern-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-lantern-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_lantern COMMAND ktmbot-gameplay-lantern-test)
endif()
# Nhận thư có quà (KiemTheMobile#454): tiêu chí xong, rồi luồng với server giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-mail-criteria-test tests/mail_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-mail-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_mail_criteria COMMAND ktmbot-gameplay-mail-criteria-test)
  add_executable(ktmbot-gameplay-mail-test tests/mail_test.cpp)
  target_link_libraries(ktmbot-gameplay-mail-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-mail-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_mail COMMAND ktmbot-gameplay-mail-test)
endif()

# Tiêu chí xong của contract Tần Lăng (KiemTheMobile#397, AGENTS.md mục cùng tên). Hàm thuần, rồi hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-emperor-tomb-criteria-test tests/emperor_tomb_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-emperor-tomb-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_emperor_tomb_criteria COMMAND ktmbot-gameplay-emperor-tomb-criteria-test)
  add_executable(ktmbot-gameplay-emperor-tomb-test tests/emperor_tomb_test.cpp)
  target_link_libraries(ktmbot-gameplay-emperor-tomb-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-emperor-tomb-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_emperor_tomb COMMAND ktmbot-gameplay-emperor-tomb-test)
  # Map thật: không đặt KTMBOT_SERVER_CONFIG thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-emperor-tomb-road-real-config-test tests/emperor_tomb_road_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-emperor-tomb-road-real-config-test PRIVATE ktmbot_gameplay_activities ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_emperor_tomb_road_real_config COMMAND ktmbot-gameplay-emperor-tomb-road-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_emperor_tomb_road_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()

# Vượt ải gia tộc (KiemTheMobile#395, AGENTS.md mục cùng tên): tiêu chí của contract, rồi cả hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-family-fuben-criteria-test tests/family_fuben_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-family-fuben-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_family_fuben_criteria COMMAND ktmbot-gameplay-family-fuben-criteria-test)
  add_executable(ktmbot-gameplay-family-fuben-test tests/family_fuben_test.cpp)
  target_link_libraries(ktmbot-gameplay-family-fuben-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-family-fuben-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_family_fuben COMMAND ktmbot-gameplay-family-fuben-test)
endif()

# Tranh đoạt lãnh thổ (KiemTheMobile#398, AGENTS.md mục cùng tên): tiêu chí của contract, rồi cả hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-guild-war-test tests/guild_war_test.cpp)
  target_link_libraries(ktmbot-gameplay-guild-war-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-guild-war-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_guild_war COMMAND ktmbot-gameplay-guild-war-test)
  add_executable(ktmbot-gameplay-guild-war-criteria-test tests/guild_war_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-guild-war-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_guild_war_criteria COMMAND ktmbot-gameplay-guild-war-criteria-test)
endif()

# Quân doanh (KiemTheMobile#396, AGENTS.md mục cùng tên): tiêu chí của contract, rồi cả hoạt động với cổng giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-military-camp-test tests/military_camp_test.cpp)
  target_link_libraries(ktmbot-gameplay-military-camp-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-military-camp-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_military_camp COMMAND ktmbot-gameplay-military-camp-test)
  add_executable(ktmbot-gameplay-military-camp-real-config-test tests/military_camp_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-military-camp-real-config-test PRIVATE ktmbot_gameplay_activities ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_military_camp_real_config COMMAND ktmbot-gameplay-military-camp-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_military_camp_real_config PROPERTIES SKIP_RETURN_CODE 77)
  add_executable(ktmbot-gameplay-military-camp-criteria-test tests/military_camp_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-military-camp-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_military_camp_criteria COMMAND ktmbot-gameplay-military-camp-criteria-test)
endif()

# Tiêu chí xong của contract nhờ giúp, đi giúp qua chat (KiemTheMobile#468, AGENTS.md).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-help-criteria-test tests/help_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-help-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_help_criteria COMMAND ktmbot-gameplay-help-criteria-test)
  add_executable(ktmbot-gameplay-help-test tests/help_test.cpp)
  target_link_libraries(ktmbot-gameplay-help-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-help-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_help COMMAND ktmbot-gameplay-help-test)
endif()

# Tiêu chí xong của contract Thương Hội trong Tống Kim (KiemTheMobile#466, AGENTS.md).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-song-jin-errand-criteria-test tests/song_jin_errand_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-song-jin-errand-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_song_jin_errand_criteria COMMAND ktmbot-gameplay-song-jin-errand-criteria-test)
endif()

# Tiêu chí xong của contract Thiên Võ Đường (KiemTheMobile#517).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-dojo-criteria-test tests/dojo_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-dojo-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_dojo_criteria COMMAND ktmbot-gameplay-dojo-criteria-test)
  add_executable(ktmbot-gameplay-dojo-test tests/dojo_test.cpp)
  target_link_libraries(ktmbot-gameplay-dojo-test PRIVATE ktmbot_gameplay_activities)
  target_compile_definitions(ktmbot-gameplay-dojo-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_dojo COMMAND ktmbot-gameplay-dojo-test)
  add_executable(ktmbot-gameplay-dojo-real-config-test tests/dojo_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-dojo-real-config-test PRIVATE ktmbot_gameplay_activities ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_dojo_real_config COMMAND ktmbot-gameplay-dojo-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_dojo_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
