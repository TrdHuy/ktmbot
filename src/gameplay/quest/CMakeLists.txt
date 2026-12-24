# Module gameplay/quest: hoạt động chính tuyến theo GameData; đi, săn, mua qua cổng Mover/Hunter/Buyer.
add_library(ktmbot_gameplay_quest STATIC main_quest.cpp)
target_compile_features(ktmbot_gameplay_quest PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_quest PUBLIC ktmcore::ktmcore OpenSSL::Crypto)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-quest-impl-test tests/main_quest_test.cpp)
  target_link_libraries(ktmbot-gameplay-quest-impl-test PRIVATE ktmbot_gameplay_quest)
  add_test(NAME module_gameplay_quest_impl COMMAND ktmbot-gameplay-quest-impl-test)
endif()
