# Module gameplay/social: tổ đội.
add_library(ktmbot_gameplay_social STATIC party_capability.cpp follower.cpp clan.cpp squad.cpp shout.cpp help_chat.cpp)
target_compile_features(ktmbot_gameplay_social PUBLIC cxx_std_20)
target_include_directories(ktmbot_gameplay_social PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_gameplay_social PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_executable(ktmbot-b6-engine-test tests/b6_engine_test.cpp)
  target_compile_features(ktmbot-b6-engine-test PRIVATE cxx_std_20)
  target_include_directories(ktmbot-b6-engine-test PRIVATE "${PROJECT_SOURCE_DIR}/src")
  add_test(NAME b6_social_engine COMMAND ktmbot-b6-engine-test)

  add_executable(ktmbot-b6-core-adapter-test tests/b6_core_adapter_test.cpp)
  target_compile_features(ktmbot-b6-core-adapter-test PRIVATE cxx_std_20)
  target_include_directories(ktmbot-b6-core-adapter-test PRIVATE "${PROJECT_SOURCE_DIR}/src")
  target_link_libraries(ktmbot-b6-core-adapter-test PRIVATE ktmcore::ktmcore)
  add_test(NAME b6_social_core_adapter COMMAND ktmbot-b6-core-adapter-test)
endif()
# make_party với config hành vi dựng từ schema và mặc định thật (tests/behavior_fixture.hpp).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-social-party-test tests/party_capability_test.cpp)
  target_link_libraries(ktmbot-gameplay-social-party-test PRIVATE ktmbot_gameplay_social)
  target_compile_definitions(ktmbot-gameplay-social-party-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_social_party COMMAND ktmbot-gameplay-social-party-test)
endif()
# Lane tổ đội: hai make_party (lead, join) qua server giả chuyển gói đội và chat; thay integration_b6_party.py đã xóa.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-social-party-lane-test tests/party_lane_test.cpp)
  target_link_libraries(ktmbot-gameplay-social-party-lane-test PRIVATE ktmbot_gameplay_social)
  target_compile_definitions(ktmbot-gameplay-social-party-lane-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_social_party_lane COMMAND ktmbot-gameplay-social-party-lane-test)
endif()
# Tiêu chí xong của contract B6 (AGENTS.md mục "Contract B6"): tổ đội thật, Follower, gia tộc và bang hội.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-social-b6-test tests/b6_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-social-b6-test PRIVATE ktmbot_gameplay_social)
  target_compile_definitions(ktmbot-gameplay-social-b6-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_social_b6_criteria COMMAND ktmbot-gameplay-social-b6-test)
endif()
# Tiêu chí xong của contract đội Hải Tặc (AGENTS.md mục "Đội tự lập").
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-social-squad-test tests/squad_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-social-squad-test PRIVATE ktmbot_gameplay_social)
  target_compile_definitions(ktmbot-gameplay-social-squad-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_social_squad_criteria COMMAND ktmbot-gameplay-social-squad-test)
endif()
# Tiêu chí xong của contract rao tìm tổ đội (KiemTheMobile#467, AGENTS.md mục cùng tên).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-social-shout-criteria-test tests/shout_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-social-shout-criteria-test PRIVATE ktmbot_gameplay_social)
  add_test(NAME module_gameplay_social_shout_criteria COMMAND ktmbot-gameplay-social-shout-criteria-test)
endif()

# Tiêu chí xong của contract nhờ giúp, đi giúp qua chat (KiemTheMobile#468, AGENTS.md).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-social-help-chat-criteria-test tests/help_chat_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-social-help-chat-criteria-test PRIVATE ktmbot_gameplay_social)
  add_test(NAME module_gameplay_social_help_chat_criteria COMMAND ktmbot-gameplay-social-help-chat-criteria-test)
  add_executable(ktmbot-gameplay-social-help-desk-test tests/help_desk_test.cpp)
  target_link_libraries(ktmbot-gameplay-social-help-desk-test PRIVATE ktmbot_gameplay_social)
  target_compile_definitions(ktmbot-gameplay-social-help-desk-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_social_help_desk COMMAND ktmbot-gameplay-social-help-desk-test)
endif()
