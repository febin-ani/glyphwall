cmake_minimum_required(VERSION 3.20)
project(GlyphwallTests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(test_preset test_preset.cpp ../src/json.cpp ../src/preset.cpp ../src/blue_noise.cpp ../src/animation.cpp ../src/app_state.cpp)
if(MSVC)
  target_compile_options(test_preset PRIVATE /W4 /utf-8)
else()
  target_compile_options(test_preset PRIVATE -Wall -Wextra -Wno-parentheses)
endif()

enable_testing()
add_test(NAME preset COMMAND test_preset ${CMAKE_CURRENT_SOURCE_DIR}/../presets)
