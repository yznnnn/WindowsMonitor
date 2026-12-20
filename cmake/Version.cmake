# Repository-root VERSION is the single source of truth for the product
# version. It carries the full SemVer string; the numeric prefix is what
# CMake's project() and the Windows FILEVERSION fields can represent.
get_filename_component(_wm_version_file "${CMAKE_CURRENT_LIST_DIR}/../VERSION" ABSOLUTE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_wm_version_file}")

file(READ "${_wm_version_file}" WM_VERSION_FILE)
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
