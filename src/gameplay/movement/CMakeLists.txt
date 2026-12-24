# Module gameplay/movement: tìm đường trên lưới map từ GameData, đi có xác nhận, qua cổng.
add_library(ktmbot_gameplay_movement STATIC mover.cpp)
target_compile_features(ktmbot_gameplay_movement PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_movement PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-movement-impl-test tests/mover_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-impl-test PRIVATE ktmbot_gameplay_movement)
  add_test(NAME module_gameplay_movement_impl COMMAND ktmbot-gameplay-movement-impl-test)
endif()
