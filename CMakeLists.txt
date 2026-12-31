cmake_minimum_required(VERSION 3.24)

# Parse the repository-root VERSION file before project() so the same SemVer
# value feeds the CMake project and the generated Windows version resources.
include(cmake/Version.cmake)
project(WindowsMonitor VERSION ${WM_VERSION_BASE} LANGUAGES CXX)

if(NOT WIN32)
  message(FATAL_ERROR "WindowsMonitor is a Windows-only project.")
endif()

if(MSVC)
  # The tray app should not require the Visual C++ redistributable.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Keep the runnable deliverables in one obvious place:
#   <build>/bin/WindowsMonitor.exe (+ SensorHost and its DLLs, probes)
#   <build>/lib/libwm_model.a, libwm_collectors.a, ...
# Build trees themselves live under ignored directories; see README.md.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
foreach(_config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/bin")
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/lib")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/lib")
endforeach()

enable_language(RC)

include(cmake/CompilerOptions.cmake)
include(cmake/VersionResources.cmake)

# vnt2_web.exe (vnt v2.0.13, Apache-2.0) is embedded as RCDATA resource 401 so
# the single-file release carries its own VNT service.
set(WM_VNT_PAYLOAD "${PROJECT_SOURCE_DIR}/third_party/vnt/vnt2_web.exe")
if(NOT EXISTS "${WM_VNT_PAYLOAD}")
  message(FATAL_ERROR "Embedded VNT payload not found: ${WM_VNT_PAYLOAD}")
endif()
file(TO_CMAKE_PATH "${WM_VNT_PAYLOAD}" WM_VNT_PAYLOAD)
configure_file("${PROJECT_SOURCE_DIR}/cmake/vnt_payload.rc.in"
               "${WM_GENERATED_DIR}/vnt_payload.rc" @ONLY)
set(WM_VNT_RESOURCE "${WM_GENERATED_DIR}/vnt_payload.rc")
set_property(SOURCE "${WM_VNT_RESOURCE}" APPEND PROPERTY
             OBJECT_DEPENDS "${PROJECT_SOURCE_DIR}/third_party/vnt/vnt2_web.exe")

# Compile definitions and include roots shared by all first-party targets.
# Linking this interface target also documents the dependency direction;
# wm_model never links wm_platform/wm_ui or any OS collector libraries.
add_library(wm_project_options INTERFACE)
target_include_directories(wm_project_options INTERFACE
  "${PROJECT_SOURCE_DIR}/src"
  "${WM_GENERATED_DIR}"
)
target_compile_definitions(wm_project_options INTERFACE
  UNICODE
  _UNICODE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  WINVER=0x0A00
  _WIN32_WINNT=0x0A00
  PSAPI_VERSION=1
)

# Layered source tree:
#   src/core/      sampling, metrics, history, hardware data, temperature IPC
#   src/vnt/       embedded vnt2_web service, HTTP API adapter and controller
#   src/platform/  registry settings, autostart and Win32 helpers
#   src/ui/        panels, taskbar bar, painting, fonts and themes
#   src/app/       process entry point and application lifecycle
add_subdirectory(src/core)
add_subdirectory(src/vnt)
add_subdirectory(src/platform)
add_subdirectory(src/ui)
add_subdirectory(src/app)

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

option(WM_BUILD_PROBE "Build the console diagnostics probes" ON)
option(WM_BUILD_CALIBRATION "Build the wm_calibrate calibration harness" ON)
add_subdirectory(tools)

option(WM_REQUIRE_SENSORHOST
       "Fail configure if the optional temperature helper cannot be built and embedded" OFF)

# The optional C# helper lives in src/sensorhost and is compiled with the .NET
# Framework csc.exe. Its output is embedded into the targets that need it.
include(cmake/SensorHost.cmake)
wm_enable_embedded_sensorhost()
