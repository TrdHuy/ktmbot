# Module gameplay/combat: đánh quái bằng đòn đánh thường theo GameData, đi lại qua Mover.
add_library(ktmbot_gameplay_combat STATIC hunter.cpp)
target_compile_features(ktmbot_gameplay_combat PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_combat PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-combat-impl-test tests/hunter_test.cpp)
  target_link_libraries(ktmbot-gameplay-combat-impl-test PRIVATE ktmbot_gameplay_combat)
  add_test(NAME module_gameplay_combat_impl COMMAND ktmbot-gameplay-combat-impl-test)
endif()
