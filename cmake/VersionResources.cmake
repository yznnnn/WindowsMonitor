# Generated version header, Windows manifest/version resource and embedded UI
# assets. The configured paths (WM_VERSION_RESOURCE, WM_UI_RESOURCE) are consumed
# by src/app/CMakeLists.txt.

# A display-only commit identifier. It is not part of the semver precedence.
find_package(Git QUIET)
set(WM_GIT_COMMIT "unknown")
if(GIT_FOUND)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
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
configure_file("${PROJECT_SOURCE_DIR}/cmake/wm_version.h.in"
               "${WM_GENERATED_DIR}/wm_version.h" @ONLY)

configure_file("${PROJECT_SOURCE_DIR}/resources/WindowsMonitor.manifest.in"
               "${WM_GENERATED_DIR}/WindowsMonitor.manifest" @ONLY)
file(TO_CMAKE_PATH "${WM_GENERATED_DIR}/WindowsMonitor.manifest" WM_MANIFEST_RC_PATH)
configure_file("${PROJECT_SOURCE_DIR}/cmake/windows_version.rc.in"
               "${WM_GENERATED_DIR}/windowsmonitor_version.rc" @ONLY)
set(WM_VERSION_RESOURCE "${WM_GENERATED_DIR}/windowsmonitor_version.rc")
set_property(SOURCE "${WM_VERSION_RESOURCE}" APPEND PROPERTY
             OBJECT_DEPENDS "${WM_GENERATED_DIR}/WindowsMonitor.manifest")

# Application icon, both taskbar-theme tray icons and the embedded font subsets.
# They are compiled into the executable so the single-file release has no
# source-tree/runtime asset dependency.
function(_wm_resource_path variable relative_path)
  file(TO_CMAKE_PATH "${PROJECT_SOURCE_DIR}/${relative_path}" value)
  set(${variable} "${value}" PARENT_SCOPE)
endfunction()

_wm_resource_path(WM_ICON_APP resources/icons/WindowsMonitor.ico)
_wm_resource_path(WM_ICON_TRAY_DARK resources/icons/Tray-Dark.ico)
_wm_resource_path(WM_ICON_TRAY_LIGHT resources/icons/Tray-Light.ico)
_wm_resource_path(WM_FONT_INTER_REGULAR resources/fonts/Inter-Regular.ttf)
_wm_resource_path(WM_FONT_INTER_BOLD resources/fonts/Inter-Bold.ttf)
_wm_resource_path(WM_FONT_NOTO_REGULAR resources/fonts/NotoSansSC-Regular.ttf)
_wm_resource_path(WM_FONT_NOTO_BOLD resources/fonts/NotoSansSC-Bold.ttf)

# Bundle third-party and font license texts as an embedded UTF-8 RCDATA text
# resource (ID 205) so the standalone exe carries its required notices and the
# About dialog can display them without external files.
set(WM_LICENSE_SOURCE_FILES
  "LICENSE"
  "THIRD_PARTY_NOTICES.md"
  "third_party/librehardwaremonitor/LICENSE-LibreHardwareMonitor.txt"
  "third_party/librehardwaremonitor/LICENSE-HidSharp.txt"
  "third_party/librehardwaremonitor/LICENSE-Microsoft-MIT.txt"
  "third_party/vnt/LICENSE"
  "resources/fonts/OFL-Inter.txt"
  "resources/fonts/OFL-NotoSansSC.txt")
set(_wm_license_bundle "WindowsMonitor Third-Party License Notices\n")
set(_wm_license_titles
  "WindowsMonitor MIT License"
  "Third-Party Notices (component and version summary)"
  "Mozilla Public License 2.0 (LibreHardwareMonitorLib, DiskInfoToolkit, RAMSPDToolkit-NDD, BlackSharp.Core)"
  "Apache License 2.0 (HidSharp)"
  "MIT License (.NET runtime assemblies)"
  "Apache License 2.0 (vnt / vnt2_web)"
  "SIL Open Font License 1.1 (Inter)"
  "SIL Open Font License 1.1 (Noto Sans SC)")
list(LENGTH WM_LICENSE_SOURCE_FILES _wm_license_count)
math(EXPR _wm_license_last "${_wm_license_count} - 1")
foreach(_i RANGE 0 ${_wm_license_last})
  list(GET WM_LICENSE_SOURCE_FILES ${_i} _rel)
  list(GET _wm_license_titles ${_i} _title)
  file(READ "${PROJECT_SOURCE_DIR}/${_rel}" _text)
  string(APPEND _wm_license_bundle
    "\n======================================================================\n${_title}\n======================================================================\n\n${_text}\n")
endforeach()
file(WRITE "${WM_GENERATED_DIR}/third_party_licenses.txt" "${_wm_license_bundle}")
file(TO_CMAKE_PATH "${WM_GENERATED_DIR}/third_party_licenses.txt" WM_LICENSE_BUNDLE)

configure_file("${PROJECT_SOURCE_DIR}/cmake/ui_assets.rc.in"
               "${WM_GENERATED_DIR}/ui_assets.rc" @ONLY)
set(WM_UI_RESOURCE "${WM_GENERATED_DIR}/ui_assets.rc")
set(_wm_ui_depends
  "${PROJECT_SOURCE_DIR}/resources/fonts/Inter-Regular.ttf"
  "${PROJECT_SOURCE_DIR}/resources/fonts/Inter-Bold.ttf"
  "${PROJECT_SOURCE_DIR}/resources/fonts/NotoSansSC-Regular.ttf"
  "${PROJECT_SOURCE_DIR}/resources/fonts/NotoSansSC-Bold.ttf"
  "${WM_LICENSE_BUNDLE}")
foreach(_lic IN LISTS WM_LICENSE_SOURCE_FILES)
  list(APPEND _wm_ui_depends "${PROJECT_SOURCE_DIR}/${_lic}")
endforeach()
list(JOIN _wm_ui_depends ";" _wm_ui_depends_str)
set_property(SOURCE "${WM_UI_RESOURCE}" APPEND PROPERTY OBJECT_DEPENDS "${_wm_ui_depends_str}")
