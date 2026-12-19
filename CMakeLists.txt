cmake_minimum_required(VERSION 3.24)

project(WindowsMonitor VERSION 0.1.0 LANGUAGES CXX)

if(MSVC)
  # The tray app should not require the Visual C++ redistributable.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

if(NOT WIN32)
  message(FATAL_ERROR "WindowsMonitor is a Windows-only project.")
endif()

add_library(wm_core STATIC
  src/core/details.cpp
  src/core/metrics.cpp
  src/core/sampler.cpp
)
target_include_directories(wm_core PUBLIC src)
target_compile_definitions(wm_core PUBLIC
  UNICODE
  _UNICODE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  WINVER=0x0A00
  _WIN32_WINNT=0x0A00
  PSAPI_VERSION=1
)
target_link_libraries(wm_core PUBLIC psapi pdh dxgi ole32)

if(MSVC)
  target_compile_options(wm_core PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  target_compile_options(wm_core PRIVATE $<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/GL>)
  target_link_options(wm_core PRIVATE $<$<CONFIG:Release>:/LTCG>)
else()
  target_compile_options(wm_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
  target_compile_options(wm_core PRIVATE $<$<CONFIG:Release>:-O3>)
endif()

add_executable(WindowsMonitor WIN32
  src/app/main.cpp
  src/app/app.cpp
  src/app/tray_icon.cpp
  src/app/flyout.cpp
  src/app/mini_bar.cpp
  src/app/settings.cpp
  src/app/autostart.cpp
  src/app/win32_utils.cpp
)
target_link_libraries(WindowsMonitor PRIVATE
  wm_core
  user32
  gdi32
  gdiplus
  shell32
  advapi32
  psapi
  wtsapi32
)
if(MSVC)
  target_compile_options(WindowsMonitor PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  target_compile_options(WindowsMonitor PRIVATE $<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/GL>)
  target_link_options(WindowsMonitor PRIVATE $<$<CONFIG:Release>:/LTCG>)
else()
  target_compile_options(WindowsMonitor PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
  target_compile_options(WindowsMonitor PRIVATE $<$<CONFIG:Release>:-O3>)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(wm_tests tests/test_core.cpp)
  target_link_libraries(wm_tests PRIVATE wm_core)
  if(MSVC)
    target_compile_options(wm_tests PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  else()
    target_compile_options(wm_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wm_tests COMMAND wm_tests)
endif()

option(WM_BUILD_PROBE "Build the console diagnostics probe" ON)
if(WM_BUILD_PROBE)
  add_executable(wm_probe tools/probe_details.cpp)
  target_link_libraries(wm_probe PRIVATE wm_core)
  if(MSVC)
    target_compile_options(wm_probe PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  else()
    target_compile_options(wm_probe PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endif()
