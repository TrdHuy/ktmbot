# Module gameplay/activities: luật chọn hoạt động và điều kiện tham gia.
add_library(ktmbot_gameplay_activities STATIC choose_activity.cpp)
target_compile_features(ktmbot_gameplay_activities PUBLIC cxx_std_20)
target_include_directories(ktmbot_gameplay_activities PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_gameplay_activities PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_ktmbot_gameplay_test(b5_eligibility tests/eligibility_test.cpp)
endif()
