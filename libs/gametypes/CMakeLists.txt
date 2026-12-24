# Thư viện libs/gametypes (architecture §8 quy tắc 9): độc lập hoàn toàn, không link thư viện nào khác trong libs/.
# Chỉ src/contract/ là public; xml.hpp, load.cpp, xml.cpp là phần cài đặt. Ngoài ktmcore chỉ dùng OpenSSL (SHA-256).
add_library(ktmbot_lib_gametypes STATIC src/load.cpp src/xml.cpp)
target_include_directories(ktmbot_lib_gametypes PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/contract")
target_link_libraries(ktmbot_lib_gametypes PUBLIC ktmcore::ktmcore PRIVATE OpenSSL::Crypto)
target_compile_features(ktmbot_lib_gametypes PUBLIC cxx_std_20)
if(BUILD_TESTING)
  foreach(name contract services_contract gamedata_contract)
    add_executable(ktmbot-lib-gametypes-${name}-test src/tests/${name}_test.cpp)
    target_link_libraries(ktmbot-lib-gametypes-${name}-test PRIVATE ktmbot_lib_gametypes)
    add_test(NAME lib_gametypes_${name} COMMAND ktmbot-lib-gametypes-${name}-test)
  endforeach()
  add_executable(ktmbot-gamedata-load-test src/tests/load_test.cpp)
  target_link_libraries(ktmbot-gamedata-load-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_load COMMAND ktmbot-gamedata-load-test)
  # Đo trên config server thật khi có; không có thì CTest ghi là bỏ qua (mã thoát 77).
  set(KTMBOT_SERVER_CONFIG "" CACHE PATH "Thư mục resources/Config của server để chạy gamedata_real_config")
  add_executable(ktmbot-gamedata-real-config-probe src/tests/real_config_probe.cpp)
  target_link_libraries(ktmbot-gamedata-real-config-probe PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_real_config COMMAND ktmbot-gamedata-real-config-probe ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_real_config PROPERTIES SKIP_RETURN_CODE 77)
  # Tiêu chí xong của contract B3 (phái, kỹ năng, dịch vụ từ LuaScripts). Tắt mặc định vì bộ đọc chưa cài;
  # PR cài đặt bỏ điều kiện KTMBOT_B3_CRITERIA để test chạy ở mọi lần build.
  option(KTMBOT_B3_CRITERIA "Build và chạy test tiêu chí xong của contract B3" OFF)
  if(KTMBOT_B3_CRITERIA)
    add_executable(ktmbot-gamedata-b3-test src/tests/b3_load_test.cpp)
    target_link_libraries(ktmbot-gamedata-b3-test PRIVATE ktmbot_lib_gametypes)
    add_test(NAME gamedata_b3 COMMAND ktmbot-gamedata-b3-test)
  endif()
  # Tiêu chí xong của contract B4 (vật phẩm, cửa hàng, giá trị trang bị, chế đồ, hồi sinh). Tắt mặc định vì bộ đọc
  # chưa cài; PR cài đặt bỏ điều kiện KTMBOT_B4_CRITERIA.
  option(KTMBOT_B4_CRITERIA "Build và chạy test tiêu chí xong của contract B4" OFF)
  if(KTMBOT_B4_CRITERIA)
    add_executable(ktmbot-gamedata-b4-test src/tests/b4_load_test.cpp)
    target_link_libraries(ktmbot-gamedata-b4-test PRIVATE ktmbot_lib_gametypes)
    add_test(NAME gamedata_b4 COMMAND ktmbot-gamedata-b4-test)
  endif()
  # Tiêu chí xong của contract đi đường an toàn (map_spawns, dịch vụ travel từ Lua). Tắt mặc định vì bộ đọc chưa cài;
  # PR cài đặt bỏ điều kiện KTMBOT_TRAVEL_CRITERIA. Cùng cờ bật test tiêu chí của src/gameplay/movement.
  option(KTMBOT_TRAVEL_CRITERIA "Build và chạy test tiêu chí xong của contract đi đường an toàn" OFF)
  if(KTMBOT_TRAVEL_CRITERIA)
    add_executable(ktmbot-gamedata-travel-test src/tests/travel_load_test.cpp)
    target_link_libraries(ktmbot-gamedata-travel-test PRIVATE ktmbot_lib_gametypes)
    add_test(NAME gamedata_travel COMMAND ktmbot-gamedata-travel-test)
  endif()
  # Tiêu chí xong của contract config hành vi (schema, hợp nhất default → world → group → bot, ghi nguyên tử, không có
  # giá trị mặc định trong code). Tắt mặc định vì bộ đọc chưa cài; PR cài đặt bỏ điều kiện KTMBOT_BEHAVIOR_CRITERIA.
  # Cùng cờ bật tests/behavior_hardcode_test.py ở gốc (grep hằng số hành vi còn sót theo module).
  option(KTMBOT_BEHAVIOR_CRITERIA "Build và chạy test tiêu chí xong của contract config hành vi" OFF)
  if(KTMBOT_BEHAVIOR_CRITERIA)
    add_executable(ktmbot-gamedata-behavior-test src/tests/behavior_config_test.cpp)
    target_link_libraries(ktmbot-gamedata-behavior-test PRIVATE ktmbot_lib_gametypes)
    add_test(NAME lib_gametypes_behavior_config
             COMMAND ktmbot-gamedata-behavior-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  endif()
endif()
