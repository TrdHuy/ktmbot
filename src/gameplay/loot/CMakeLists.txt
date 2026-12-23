# Module gameplay/loot: nhặt đồ rơi đã duyệt quanh bot, đi tới đồ rơi qua Mover.
add_library(ktmbot_gameplay_loot STATIC looter.cpp)
target_compile_features(ktmbot_gameplay_loot PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_loot PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-loot-impl-test tests/looter_test.cpp)
  target_link_libraries(ktmbot-gameplay-loot-impl-test PRIVATE ktmbot_gameplay_loot)
  add_test(NAME module_gameplay_loot_impl COMMAND ktmbot-gameplay-loot-impl-test)
endif()
