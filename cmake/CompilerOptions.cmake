# Warning options shared by every first-party C++ target. Call without a
# keyword for tests/tools; pass STRICT for production code to also enable
# conversion and shadow diagnostics under GCC/Clang.
function(wm_apply_compile_options target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    if(ARGC GREATER 1 AND ARGV1 STREQUAL "STRICT")
      target_compile_options(${target} PRIVATE -Wconversion -Wshadow)
    endif()
  endif()
endfunction()

# Release-only sizing flags used by the shipping library/executable.
function(wm_enable_release_optimizations target)
  if(MSVC)
    target_compile_options(${target} PRIVATE
      $<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/GL> $<$<CONFIG:Release>:/guard:cf>)
    get_target_property(_wm_target_type ${target} TYPE)
    if(NOT _wm_target_type STREQUAL "STATIC_LIBRARY")
      target_link_options(${target} PRIVATE
        $<$<CONFIG:Release>:/LTCG>
        $<$<CONFIG:Release>:/guard:cf>
        $<$<CONFIG:Release>:/CETCOMPAT>
        $<$<CONFIG:Release>:/DYNAMICBASE>
        $<$<CONFIG:Release>:/NXCOMPAT>)
    endif()
  else()
    target_compile_options(${target} PRIVATE
      $<$<CONFIG:Release>:-O3> $<$<CONFIG:Release>:-fstack-protector-strong>)
    get_target_property(_wm_target_type ${target} TYPE)
    if(NOT _wm_target_type STREQUAL "STATIC_LIBRARY")
      target_link_options(${target} PRIVATE
        $<$<CONFIG:Release>:-fstack-protector-strong>
        $<$<CONFIG:Release>:-Wl,--dynamicbase,--nxcompat>)
    endif()
  endif()
endfunction()
