cmake_minimum_required(VERSION 3.20)
project(Glyphwall VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
  message(FATAL_ERROR "Glyphwall targets Windows. On Linux, cross-compile with -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake")
endif()

add_executable(glyphwall WIN32
  src/main.cpp
  src/app.cpp
  src/desktop_host.cpp
  src/renderer.cpp
  src/glyph_atlas.cpp
  src/blue_noise.cpp
  src/image_source.cpp
  src/animation.cpp
  src/video_source.cpp
  src/power_monitor.cpp
  src/tray.cpp
  src/settings_window.cpp
  src/preset.cpp
  src/app_state.cpp
  src/json.cpp
  src/paths.cpp
  src/log.cpp
  src/glyphwall.rc
)

# The resource compiler's includes aren't tracked, so a new icon or manifest would otherwise be ignored.
set_source_files_properties(src/glyphwall.rc PROPERTIES OBJECT_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/glyphwall.ico;${CMAKE_CURRENT_SOURCE_DIR}/src/glyphwall.manifest")

target_compile_definitions(glyphwall PRIVATE
  UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
  WINVER=0x0A00 _WIN32_WINNT=0x0A00
  GLYPHWALL_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(glyphwall PRIVATE
  d3d11 dxgi d3dcompiler windowscodecs ole32 shell32 user32 gdi32 advapi32 wtsapi32 uuid
  mfplat mfreadwrite mfuuid shcore comctl32 comdlg32 dwmapi uxtheme gdiplus
)

if(MSVC)
  target_compile_options(glyphwall PRIVATE /W4 /permissive- /utf-8)
  set_property(TARGET glyphwall PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_options(glyphwall PRIVATE /MANIFEST:NO)
else()
  target_compile_options(glyphwall PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type -Wno-missing-field-initializers)
  target_link_options(glyphwall PRIVATE -static -municode)
endif()

# Shaders and presets ship next to the executable so they can be edited and hot-reloaded.
add_custom_command(TARGET glyphwall POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/shaders $<TARGET_FILE_DIR:glyphwall>/shaders
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/presets $<TARGET_FILE_DIR:glyphwall>/presets
)

install(TARGETS glyphwall RUNTIME DESTINATION .)
install(DIRECTORY shaders presets DESTINATION .)
install(FILES LICENSE README.md DESTINATION .)
