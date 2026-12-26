# Module gameplay/mount: lên, xuống ngựa để đi nhanh hơn (KiemTheMobile#287).
add_library(ktmbot_gameplay_mount STATIC rider.cpp)
target_compile_features(ktmbot_gameplay_mount PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_mount PUBLIC ktmcore::ktmcore)
# Tiêu chí xong của contract thú cưỡi (AGENTS.md).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-mount-criteria-test tests/mount_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-mount-criteria-test PRIVATE ktmbot_gameplay_mount)
  # Fixture config hành vi (tests/behavior_fixture.hpp): schema và mặc định của đúng bản repo.
  target_compile_definitions(ktmbot-gameplay-mount-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_mount_criteria COMMAND ktmbot-gameplay-mount-criteria-test)
endif()
