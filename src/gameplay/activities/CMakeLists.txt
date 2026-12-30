# Module gameplay/activities: luật chọn hoạt động và điều kiện tham gia.
add_library(ktmbot_gameplay_activities STATIC choose_activity.cpp gifts.cpp train.cpp xoyo.cpp xoyo_rules.cpp)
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
# Tiêu chí xong của contract Du Long Các (KiemTheMobile#389, AGENTS.md mục cùng tên). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_YOU_LONG_CRITERIA)
  add_executable(ktmbot-gameplay-you-long-criteria-test tests/you_long_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-you-long-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_you_long_criteria COMMAND ktmbot-gameplay-you-long-criteria-test)
endif()
# Tiêu chí xong của contract Bí Cảnh (KiemTheMobile#392, AGENTS.md mục cùng tên). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_MI_JING_CRITERIA)
  add_executable(ktmbot-gameplay-mi-jing-criteria-test tests/mi_jing_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-mi-jing-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_mi_jing_criteria COMMAND ktmbot-gameplay-mi-jing-criteria-test)
endif()
# Tiêu chí xong của contract Bạch Hổ Đường (KiemTheMobile#394, AGENTS.md mục cùng tên). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_BAI_HU_TANG_CRITERIA)
  add_executable(ktmbot-gameplay-bai-hu-tang-criteria-test tests/bai_hu_tang_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-bai-hu-tang-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_bai_hu_tang_criteria COMMAND ktmbot-gameplay-bai-hu-tang-criteria-test)
endif()

# Tiêu chí xong của contract Tống Kim (KiemTheMobile#390, AGENTS.md mục cùng tên). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_SONG_JIN_CRITERIA)
  add_executable(ktmbot-gameplay-song-jin-criteria-test tests/song_jin_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-song-jin-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_song_jin_criteria COMMAND ktmbot-gameplay-song-jin-criteria-test)
endif()

# Tiêu chí xong của contract Thi đấu môn phái (KiemTheMobile#391, AGENTS.md mục cùng tên). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_FACTION_BATTLE_CRITERIA)
  add_executable(ktmbot-gameplay-faction-battle-criteria-test tests/faction_battle_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-faction-battle-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_faction_battle_criteria COMMAND ktmbot-gameplay-faction-battle-criteria-test)
endif()
