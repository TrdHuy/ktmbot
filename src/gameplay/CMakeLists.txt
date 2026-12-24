# Module gameplay: file lắp ráp brain.cpp cài make_brain, nối các module con qua contract của chúng.
add_library(ktmbot_gameplay STATIC brain.cpp)
target_compile_features(ktmbot_gameplay PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay PUBLIC ktmbot_gameplay_quest ktmbot_gameplay_combat ktmbot_gameplay_survival
  ktmbot_gameplay_loot ktmbot_gameplay_economy ktmbot_gameplay_build ktmbot_gameplay_movement ktmbot_gameplay_activities
  ktmbot_lib_gametypes ktmcore::ktmcore OpenSSL::Crypto)
if(BUILD_TESTING)
  # Bộ não với Outfitter, Crafter giả; config hành vi dựng từ config/ của repo (schema + mặc định).
  add_executable(ktmbot-gameplay-brain-test tests/brain_test.cpp)
  target_link_libraries(ktmbot-gameplay-brain-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_brain COMMAND ktmbot-gameplay-brain-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  # Tiêu chí xong của contract B5 cho bộ não (cờ khai báo ở libs/gametypes/CMakeLists.txt); PR cài đặt bỏ điều kiện.
  if(KTMBOT_B5_CRITERIA)
    add_executable(ktmbot-gameplay-army-test tests/army_criteria_test.cpp)
    target_link_libraries(ktmbot-gameplay-army-test PRIVATE ktmbot_gameplay)
    add_test(NAME module_gameplay_army_criteria COMMAND ktmbot-gameplay-army-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  endif()
endif()
