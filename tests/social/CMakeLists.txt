# Owned by B6. Chat 0 wires add_subdirectory(tests/social) from the root CMake.
add_executable(ktmbot-b6-engine-test b6_engine_test.cpp)
target_compile_features(ktmbot-b6-engine-test PRIVATE cxx_std_20)
target_include_directories(ktmbot-b6-engine-test PRIVATE "${PROJECT_SOURCE_DIR}/src")
add_test(NAME b6_social_engine COMMAND ktmbot-b6-engine-test)

add_executable(ktmbot-b6-core-adapter-test b6_core_adapter_test.cpp)
target_compile_features(ktmbot-b6-core-adapter-test PRIVATE cxx_std_20)
target_include_directories(ktmbot-b6-core-adapter-test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(ktmbot-b6-core-adapter-test PRIVATE ktmcore::ktmcore)
add_test(NAME b6_social_core_adapter COMMAND ktmbot-b6-core-adapter-test)
