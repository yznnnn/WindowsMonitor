if(NOT DEFINED SOURCE_DIR)
  message(FATAL_ERROR "SOURCE_DIR must be provided")
endif()

function(check_forbidden_includes layer pattern)
  file(GLOB_RECURSE sources
    "${SOURCE_DIR}/src/${layer}/*.cpp"
    "${SOURCE_DIR}/src/${layer}/*.h"
    "${SOURCE_DIR}/src/${layer}/*.hpp")
  foreach(source IN LISTS sources)
    file(STRINGS "${source}" include_lines REGEX "^[ \t]*#[ \t]*include")
    foreach(line IN LISTS include_lines)
      if(line MATCHES "${pattern}")
        file(RELATIVE_PATH relative "${SOURCE_DIR}" "${source}")
        message(FATAL_ERROR "Forbidden ${layer} include in ${relative}: ${line}")
      endif()
    endforeach()
  endforeach()
endfunction()

# Keep the documented dependency direction mechanical. App is the composition
# root and may depend on every layer; the lower layers may only point downward.
check_forbidden_includes(core "platform/|ui/|app/|vnt/")
check_forbidden_includes(vnt "platform/|ui/|app/")
check_forbidden_includes(platform "ui/|app/")
check_forbidden_includes(ui "app/|platform/settings[.]h")

# wm_platform only shares the plain settings model and its validation rule with
# core. Allow those headers explicitly so a Windows adapter cannot quietly grow
# a dependency on collectors, PDH internals or UI-facing view models.
file(GLOB_RECURSE platform_sources
  "${SOURCE_DIR}/src/platform/*.cpp"
  "${SOURCE_DIR}/src/platform/*.h"
  "${SOURCE_DIR}/src/platform/*.hpp")
foreach(source IN LISTS platform_sources)
  file(STRINGS "${source}" include_lines REGEX "^[ \t]*#[ \t]*include")
  foreach(line IN LISTS include_lines)
    if(line MATCHES "core/" AND
       NOT line MATCHES "core/(app_settings|settings_update)[.]h")
      file(RELATIVE_PATH relative "${SOURCE_DIR}" "${source}")
      message(FATAL_ERROR
        "wm_platform may only include the core settings model headers: ${relative}: ${line}")
    endif()
  endforeach()
endforeach()

message(STATUS "Source layering check passed")
