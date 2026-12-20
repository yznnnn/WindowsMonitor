cmake_minimum_required(VERSION 3.24)

# The repository-root VERSION file is the single source of truth for the
# product version. It carries the full SemVer string; the numeric prefix is
# what CMake's project() and the Windows FILEVERSION fields can represent.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" WM_VERSION_FILE)
string(STRIP "${WM_VERSION_FILE}" WM_VERSION)
if(NOT WM_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+(-[0-9A-Za-z.-]+)?$")
  message(FATAL_ERROR
    "VERSION must contain a semantic version such as 0.2.0 or 0.2.0-rc.1; got '${WM_VERSION}'")
endif()
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" WM_VERSION_BASE "${WM_VERSION}")
string(REPLACE "." ";" _wm_version_parts "${WM_VERSION_BASE}")
list(GET _wm_version_parts 0 WM_VERSION_MAJOR)
list(GET _wm_version_parts 1 WM_VERSION_MINOR)
list(GET _wm_version_parts 2 WM_VERSION_PATCH)
foreach(_wm_part WM_VERSION_MAJOR WM_VERSION_MINOR WM_VERSION_PATCH)
  if(${_wm_part} GREATER 65535)
    message(FATAL_ERROR "VERSION component ${_wm_part} does not fit a 16-bit Windows version field")
  endif()
endforeach()
if("${WM_VERSION}" MATCHES "-")
  set(WM_VERSION_FILEFLAGS "0x1L")  # VS_FF_PRERELEASE
else()
  set(WM_VERSION_FILEFLAGS "0x0L")
endif()
set(WM_VERSION_COMMA "${WM_VERSION_MAJOR},${WM_VERSION_MINOR},${WM_VERSION_PATCH},0")
set(WM_VERSION_FOUR_PART "${WM_VERSION_MAJOR}.${WM_VERSION_MINOR}.${WM_VERSION_PATCH}.0")

project(WindowsMonitor VERSION ${WM_VERSION_BASE} LANGUAGES CXX)

if(MSVC)
  # The tray app should not require the Visual C++ redistributable.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# Keep the runnable deliverables in one obvious place:
#   build/bin/WindowsMonitor.exe (+ SensorHost and its DLLs, probes)
#   build/lib/libwm_core.a
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
foreach(_config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/bin")
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/lib")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/lib")
endforeach()

if(NOT WIN32)
  message(FATAL_ERROR "WindowsMonitor is a Windows-only project.")
endif()

enable_language(RC)

# A display-only commit identifier. It is not part of the semver precedence.
find_package(Git QUIET)
set(WM_GIT_COMMIT "unknown")
if(GIT_FOUND)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE WM_GIT_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE _wm_git_result)
  if(NOT _wm_git_result EQUAL 0 OR WM_GIT_COMMIT STREQUAL "")
    set(WM_GIT_COMMIT "unknown")
  endif()
endif()

set(WM_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${WM_GENERATED_DIR}")
configure_file("${CMAKE_SOURCE_DIR}/cmake/wm_version.h.in"
               "${WM_GENERATED_DIR}/wm_version.h" @ONLY)

# Version metadata, application manifest and embedded temperature payload.
configure_file("${CMAKE_SOURCE_DIR}/resources/WindowsMonitor.manifest.in"
               "${WM_GENERATED_DIR}/WindowsMonitor.manifest" @ONLY)
file(TO_CMAKE_PATH "${WM_GENERATED_DIR}/WindowsMonitor.manifest" WM_MANIFEST_RC_PATH)
configure_file("${CMAKE_SOURCE_DIR}/cmake/windows_version.rc.in"
               "${WM_GENERATED_DIR}/windowsmonitor_version.rc" @ONLY)
set(WM_VERSION_RESOURCE "${WM_GENERATED_DIR}/windowsmonitor_version.rc")
set_property(SOURCE "${WM_VERSION_RESOURCE}" APPEND PROPERTY
             OBJECT_DEPENDS "${WM_GENERATED_DIR}/WindowsMonitor.manifest")

# D2 identity resources from the UI delivery: application icon and both
# taskbar-theme tray icons. They are embedded so the single-file release keeps
# working without the source tree.
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/WindowsMonitor.ico"
     WM_ICON_APP)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/Tray-Dark.ico"
     WM_ICON_TRAY_DARK)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/Tray-Light.ico"
     WM_ICON_TRAY_LIGHT)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter-Regular.ttf"
     WM_FONT_INTER_REGULAR)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter-Bold.ttf"
     WM_FONT_INTER_BOLD)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/NotoSansSC-Regular.ttf"
     WM_FONT_NOTO_REGULAR)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/NotoSansSC-Bold.ttf"
     WM_FONT_NOTO_BOLD)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ui_assets.rc.in"
               "${WM_GENERATED_DIR}/ui_assets.rc" @ONLY)
set(WM_UI_RESOURCE "${WM_GENERATED_DIR}/ui_assets.rc")
set_property(SOURCE "${WM_UI_RESOURCE}" APPEND PROPERTY OBJECT_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter-Regular.ttf;${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/Inter-Bold.ttf;${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/NotoSansSC-Regular.ttf;${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/NotoSansSC-Bold.ttf")

add_library(wm_core STATIC
  src/core/details.cpp
  src/core/hardware_info.cpp
  src/core/history.cpp
  src/core/metrics.cpp
  src/core/network.cpp
  src/core/sampler.cpp
  src/core/temperature_client.cpp
  src/core/temperature_payload.cpp
  src/core/thermal.cpp
)
target_include_directories(wm_core PUBLIC src "${WM_GENERATED_DIR}")
target_compile_definitions(wm_core PUBLIC
  UNICODE
  _UNICODE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  WINVER=0x0A00
  _WIN32_WINNT=0x0A00
  PSAPI_VERSION=1
)
target_link_libraries(wm_core PUBLIC psapi pdh dxgi ole32 oleaut32 wbemuuid shell32 iphlpapi ws2_32 setupapi bcrypt)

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
  src/app/taskbar_bar.cpp
  src/app/settings.cpp
  src/app/ui_data.cpp
  src/app/ui_fonts.cpp
  src/app/ui_paint.cpp
  src/app/autostart.cpp
  src/app/win32_utils.cpp
  "${WM_VERSION_RESOURCE}"
  "${WM_UI_RESOURCE}"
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
  taskschd
  oleaut32
  uuid
)
if(MSVC)
  target_compile_options(WindowsMonitor PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  target_compile_options(WindowsMonitor PRIVATE $<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/GL>)
  target_link_options(WindowsMonitor PRIVATE $<$<CONFIG:Release>:/LTCG>)
else()
  target_compile_options(WindowsMonitor PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
  target_compile_options(WindowsMonitor PRIVATE $<$<CONFIG:Release>:-O3>)
  # The MinGW linker otherwise keeps a COFF symbol table in the release exe.
  target_link_options(WindowsMonitor PRIVATE $<$<CONFIG:Release>:-s>)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(wm_tests tests/test_core.cpp src/app/ui_data.cpp)
  target_link_libraries(wm_tests PRIVATE wm_core)
  if(MSVC)
    target_compile_options(wm_tests PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  else()
    target_compile_options(wm_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wm_tests COMMAND wm_tests)
endif()

option(WM_REQUIRE_SENSORHOST
       "Fail configure if the optional temperature helper cannot be built and embedded" OFF)

option(WM_BUILD_PROBE "Build the console diagnostics probe" ON)
if(WM_BUILD_PROBE)
  add_executable(wm_probe tools/probe_details.cpp)
  target_link_libraries(wm_probe PRIVATE wm_core)
  if(MSVC)
    target_compile_options(wm_probe PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  else()
    target_compile_options(wm_probe PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  add_executable(wm_temp_probe tools/probe_temperature.cpp)
  target_link_libraries(wm_temp_probe PRIVATE wm_core)
  if(MSVC)
    target_compile_options(wm_temp_probe PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  else()
    target_compile_options(wm_temp_probe PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endif()

option(WM_BUILD_CALIBRATION "Build the wm_calibrate calibration harness" ON)
if(WM_BUILD_CALIBRATION)
  add_executable(wm_calibrate tools/calibrate.cpp)
  target_link_libraries(wm_calibrate PRIVATE wm_core d3d11 dxgi d3dcompiler winmm)
  if(MSVC)
    target_compile_options(wm_calibrate PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  else()
    target_compile_options(wm_calibrate PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endif()

# Optional temperature helper. It is a small .NET Framework executable because
# LibreHardwareMonitorLib exposes the sensor access needed for CPU/GPU
# temperatures. The main application stays native and never loads these DLLs.
set(WM_SENSORHOST_CSC "$ENV{SystemRoot}/Microsoft.NET/Framework64/v4.0.30319/csc.exe")
if(EXISTS "${WM_SENSORHOST_CSC}")
  get_filename_component(WM_SENSORHOST_CSC_DIR "${WM_SENSORHOST_CSC}" DIRECTORY)
  set(WM_SENSORHOST_BUILD_DIR "${CMAKE_BINARY_DIR}/sensorhost")
  set(WM_SENSORHOST_EXE "${WM_SENSORHOST_BUILD_DIR}/WindowsMonitor.SensorHost.exe")
  # csc.exe misparses forward-slash source paths, and the Makefile
  # generators rewrite command-line paths to forward slashes. Pass a
  # response file with native paths instead.
  string(REPLACE "/" "\\" WM_SENSORHOST_SOURCE_RSP "${CMAKE_SOURCE_DIR}/sensorhost/SensorHost.cs")
  string(REPLACE "/" "\\" WM_SENSORHOST_LHM_RSP "${CMAKE_SOURCE_DIR}/third_party/librehardwaremonitor/LibreHardwareMonitorLib.dll")
  string(REPLACE "/" "\\" WM_SENSORHOST_HID_RSP "${CMAKE_SOURCE_DIR}/third_party/librehardwaremonitor/HidSharp.dll")
  string(REPLACE "/" "\\" WM_SENSORHOST_SM_RSP "${WM_SENSORHOST_CSC_DIR}/System.Management.dll")
  string(REPLACE "/" "\\" WM_SENSORHOST_EXE_RSP "${WM_SENSORHOST_EXE}")
  set(WM_SENSORHOST_RSP "${WM_SENSORHOST_BUILD_DIR}/SensorHost.rsp")
  file(WRITE "${WM_SENSORHOST_RSP}"
    "/nologo\n"
    "/target:winexe\n"
    "/platform:x64\n"
    "/optimize+\n"
    "/r:${WM_SENSORHOST_LHM_RSP}\n"
    "/r:${WM_SENSORHOST_HID_RSP}\n"
    "/r:${WM_SENSORHOST_SM_RSP}\n"
    "/out:${WM_SENSORHOST_EXE_RSP}\n"
    "${WM_SENSORHOST_SOURCE_RSP}\n"
  )
  file(MAKE_DIRECTORY "${WM_SENSORHOST_BUILD_DIR}")
  set(WM_LHM_RUNTIME_DIR "${CMAKE_SOURCE_DIR}/third_party/librehardwaremonitor")
  # LibreHardwareMonitorLib 0.9.6 (net472/win-x64) plus the minimal dependency
  # closure used by the CPU/GPU-only helper. Keep this list in sync with
  # kPayloadSpecs in src/core/temperature_payload.cpp.
  set(WM_LHM_FILES
    LibreHardwareMonitorLib.dll
    HidSharp.dll
    DiskInfoToolkit.dll
    RAMSPDToolkit-NDD.dll
    BlackSharp.Core.dll
    System.Memory.dll
    System.Buffers.dll
    System.Numerics.Vectors.dll
    System.Runtime.CompilerServices.Unsafe.dll
    System.Security.AccessControl.dll
    System.Security.Principal.Windows.dll
    System.Threading.AccessControl.dll
  )
  set(WM_LHM_SOURCE_PATHS "")
  set(WM_SENSORHOST_RUNTIME_FILES "${WM_SENSORHOST_EXE}")
  foreach(_wm_lhm_file IN LISTS WM_LHM_FILES)
    list(APPEND WM_LHM_SOURCE_PATHS "${WM_LHM_RUNTIME_DIR}/${_wm_lhm_file}")
    configure_file("${WM_LHM_RUNTIME_DIR}/${_wm_lhm_file}"
                   "${WM_SENSORHOST_BUILD_DIR}/${_wm_lhm_file}" COPYONLY)
    list(APPEND WM_SENSORHOST_RUNTIME_FILES "${WM_SENSORHOST_BUILD_DIR}/${_wm_lhm_file}")
  endforeach()
  add_custom_command(
    OUTPUT "${WM_SENSORHOST_EXE}"
    # csc.exe misparses forward-slash source paths, and the Makefile
    # generators rewrite command-line paths to forward slashes. Pass a
    # response file with native paths instead.
    COMMAND "${WM_SENSORHOST_CSC}" "@SensorHost.rsp"
    WORKING_DIRECTORY "${WM_SENSORHOST_BUILD_DIR}"
    DEPENDS
      "${CMAKE_SOURCE_DIR}/sensorhost/SensorHost.cs"
      ${WM_LHM_SOURCE_PATHS}
      "${WM_SENSORHOST_RSP}"
    COMMENT "Compiling WindowsMonitor.SensorHost"
    VERBATIM
  )
  add_custom_target(sensorhost ALL DEPENDS "${WM_SENSORHOST_EXE}")
  add_dependencies(WindowsMonitor sensorhost)
  if(TARGET wm_temp_probe)
    add_dependencies(wm_temp_probe sensorhost)
  endif()
  if(TARGET wm_tests)
    add_dependencies(wm_tests sensorhost)
  endif()

  # The release artifact is one executable: the temperature helper and its
  # managed dependencies are embedded as RCDATA and extracted only on demand.
  set(WM_PAYLOAD_RC_LINES "")
  set(_wm_payload_resource_id 301)
  foreach(_wm_runtime_file IN LISTS WM_SENSORHOST_RUNTIME_FILES)
    file(TO_CMAKE_PATH "${_wm_runtime_file}" _wm_runtime_file_cmake)
    string(APPEND WM_PAYLOAD_RC_LINES
           "${_wm_payload_resource_id} RCDATA \"${_wm_runtime_file_cmake}\"\n")
    math(EXPR _wm_payload_resource_id "${_wm_payload_resource_id}+1")
  endforeach()
  configure_file("${CMAKE_SOURCE_DIR}/cmake/temperature_payload.rc.in"
                 "${WM_GENERATED_DIR}/temperature_payload.rc" @ONLY)
  set(WM_PAYLOAD_RESOURCE "${WM_GENERATED_DIR}/temperature_payload.rc")
  set_property(SOURCE "${WM_PAYLOAD_RESOURCE}" APPEND PROPERTY
               OBJECT_DEPENDS ${WM_SENSORHOST_RUNTIME_FILES})
  target_sources(WindowsMonitor PRIVATE "${WM_PAYLOAD_RESOURCE}")
  if(TARGET wm_temp_probe)
    target_sources(wm_temp_probe PRIVATE "${WM_PAYLOAD_RESOURCE}")
  endif()
  if(TARGET wm_tests)
    target_sources(wm_tests PRIVATE "${WM_PAYLOAD_RESOURCE}")
    target_compile_definitions(wm_tests PRIVATE WM_HAVE_EMBEDDED_SENSORHOST=1)
  endif()
elseif(WM_REQUIRE_SENSORHOST)
  message(FATAL_ERROR
    "WM_REQUIRE_SENSORHOST=ON, but the .NET Framework C# compiler was not found at "
    "${WM_SENSORHOST_CSC}; the temperature helper cannot be embedded")
else()
  message(WARNING
    "C# compiler not found; WindowsMonitor.SensorHost will not be embedded "
    "(set WM_REQUIRE_SENSORHOST=ON to make this a configure error)")
endif()
