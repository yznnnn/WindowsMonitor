add_library(wm_platform STATIC
  autostart.cpp
  settings.cpp
  win32_utils.cpp
)

target_link_libraries(wm_platform PUBLIC wm_project_options)
target_link_libraries(wm_platform PRIVATE
  user32 shell32 advapi32 taskschd ole32 oleaut32 uuid
)

wm_apply_compile_options(wm_platform STRICT)
wm_enable_release_optimizations(wm_platform)
