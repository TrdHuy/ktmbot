# Module gameplay/movement: tìm đường trên lưới map từ GameData, đi có xác nhận, qua cổng.
add_library(ktmbot_gameplay_movement STATIC mover.cpp route.cpp)
target_compile_features(ktmbot_gameplay_movement PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_movement PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-movement-impl-test tests/mover_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-impl-test PRIVATE ktmbot_gameplay_movement)
  # Fixture config hành vi (tests/behavior_fixture.hpp): schema và mặc định của đúng bản repo.
  target_compile_definitions(ktmbot-gameplay-movement-impl-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_movement_impl COMMAND ktmbot-gameplay-movement-impl-test)
endif()
# Tiêu chí xong của contract đi đường an toàn (quy tắc thuần trong contract/movement.hpp): chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-movement-travel-criteria-test tests/travel_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-travel-criteria-test PRIVATE ktmbot_gameplay_movement)
  add_test(NAME module_gameplay_movement_travel_criteria COMMAND ktmbot-gameplay-movement-travel-criteria-test)
  # Config server thật: chạy với -DKTMBOT_SERVER_CONFIG=<resources/Config>; không đặt thì bỏ qua (mã 77).
  add_executable(ktmbot-gameplay-movement-travel-real-config-test tests/travel_real_config_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-travel-real-config-test PRIVATE ktmbot_gameplay_movement ktmbot_lib_gametypes)
  add_test(NAME module_gameplay_movement_travel_real_config
           COMMAND ktmbot-gameplay-movement-travel-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(module_gameplay_movement_travel_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tiêu chí xong của contract di-nhu-client (đi như client thật).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-movement-client-move-test tests/client_move_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-client-move-test PRIVATE ktmbot_gameplay_movement)
  target_compile_definitions(ktmbot-gameplay-movement-client-move-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_movement_client_move COMMAND ktmbot-gameplay-movement-client-move-test)
endif()
# Tiêu chí xong của contract luôn ở trong game.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-movement-in-game-criteria-test tests/in_game_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-in-game-criteria-test PRIVATE ktmbot_gameplay_movement)
  target_compile_definitions(ktmbot-gameplay-movement-in-game-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_movement_in_game_criteria COMMAND ktmbot-gameplay-movement-in-game-criteria-test)
endif()
# Tiêu chí xong của contract thú cưỡi (KiemTheMobile#287).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-movement-mount-test tests/mount_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-mount-test PRIVATE ktmbot_gameplay_movement)
  target_compile_definitions(ktmbot-gameplay-movement-mount-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_movement_mount COMMAND ktmbot-gameplay-movement-mount-test)
  # Tốc chạy đổi giữa một chặng.
  add_executable(ktmbot-gameplay-movement-mount-speed-test tests/mount_speed_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-mount-speed-test PRIVATE ktmbot_gameplay_movement)
  target_compile_definitions(ktmbot-gameplay-movement-mount-speed-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_movement_mount_speed COMMAND ktmbot-gameplay-movement-mount-speed-test)
endif()
# Kẹt đường (KiemTheMobile#316, #317): có lối mà không tìm ra, cổng không tới được, vị trí lệch với server.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-movement-stuck-test tests/stuck_test.cpp)
  target_link_libraries(ktmbot-gameplay-movement-stuck-test PRIVATE ktmbot_gameplay_movement)
  target_compile_definitions(ktmbot-gameplay-movement-stuck-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_movement_stuck COMMAND ktmbot-gameplay-movement-stuck-test)
endif()
