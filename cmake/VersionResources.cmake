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

configure_file("${PROJECT_SOURCE_DIR}/cmake/ui_assets.rc.in"
               "${WM_GENERATED_DIR}/ui_assets.rc" @ONLY)
set(WM_UI_RESOURCE "${WM_GENERATED_DIR}/ui_assets.rc")
set_property(SOURCE "${WM_UI_RESOURCE}" APPEND PROPERTY OBJECT_DEPENDS
             "${PROJECT_SOURCE_DIR}/resources/fonts/Inter-Regular.ttf;${PROJECT_SOURCE_DIR}/resources/fonts/Inter-Bold.ttf;${PROJECT_SOURCE_DIR}/resources/fonts/NotoSansSC-Regular.ttf;${PROJECT_SOURCE_DIR}/resources/fonts/NotoSansSC-Bold.ttf")
