# GameData: đọc config server thành contracts::GameData chỉ đọc. Không thêm thư viện ngoài OpenSSL (SHA-256).
add_library(ktmbot_gamedata STATIC load.cpp xml.cpp)
target_compile_features(ktmbot_gamedata PUBLIC cxx_std_20)
# Chỉ contract/ của module và contract gốc là public (architecture §8 quy tắc 3); xml.hpp là phần cài đặt.
target_include_directories(ktmbot_gamedata PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract" "${CMAKE_CURRENT_SOURCE_DIR}/../contract")
target_link_libraries(ktmbot_gamedata PRIVATE OpenSSL::Crypto)
if(BUILD_TESTING)
  # Đo trên config server thật khi có; không có thì CTest ghi là bỏ qua (mã thoát 77).
  set(KTMBOT_SERVER_CONFIG "" CACHE PATH "Thư mục resources/Config của server để chạy gamedata_real_config")
  add_executable(ktmbot-gamedata-real-config-probe tests/real_config_probe.cpp)
  target_link_libraries(ktmbot-gamedata-real-config-probe PRIVATE ktmbot_gamedata)
  add_test(NAME gamedata_real_config COMMAND ktmbot-gamedata-real-config-probe ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
