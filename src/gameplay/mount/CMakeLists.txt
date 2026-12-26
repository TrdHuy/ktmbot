# Module gameplay/mount: lên, xuống ngựa để đi nhanh hơn (KiemTheMobile#287).
# Target ktmbot_gameplay_mount do PR cài đặt thêm.
# Tiêu chí xong của contract thú cưỡi (AGENTS.md); PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_MOUNT_CRITERIA)
  add_executable(ktmbot-gameplay-mount-criteria-test tests/mount_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-mount-criteria-test PRIVATE ktmbot_gameplay_mount)
  # Fixture config hành vi (tests/behavior_fixture.hpp): schema và mặc định của đúng bản repo.
  target_compile_definitions(ktmbot-gameplay-mount-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_mount_criteria COMMAND ktmbot-gameplay-mount-criteria-test)
endif()
