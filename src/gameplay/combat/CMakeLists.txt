# Module gameplay/combat: đánh quái bằng đòn đánh thường theo GameData, đi lại qua Mover.
add_library(ktmbot_gameplay_combat STATIC hunter.cpp)
target_compile_features(ktmbot_gameplay_combat PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_combat PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-impl-test tests/hunter_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-impl-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_impl COMMAND ktmbot-gameplay-combat-impl-test)
endif()
# Tiêu chí xong của contract B4 (quy tắc thuần trong contract/combat.hpp). Tắt mặc định vì chưa có cài đặt;
# PR cài đặt bỏ điều kiện KTMBOT_B4_CRITERIA để test chạy ở mọi lần build.
option(KTMBOT_B4_CRITERIA "Build và chạy test tiêu chí xong của contract B4" OFF)
if(BUILD_TESTING AND KTMBOT_B4_CRITERIA)
  add_executable(ktmbot-gameplay-combat-b4-criteria-test tests/b4_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-b4-criteria-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_b4_criteria COMMAND ktmbot-gameplay-combat-b4-criteria-test)
endif()
