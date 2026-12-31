add_executable(WindowsMonitor WIN32
  main.cpp
  app.cpp
  "${WM_VERSION_RESOURCE}"
  "${WM_UI_RESOURCE}"
  "${WM_VNT_RESOURCE}"
)

target_link_libraries(WindowsMonitor PRIVATE
  wm_ui
  wm_platform
  wm_collectors
  wm_vnt
  wm_model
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

wm_apply_compile_options(WindowsMonitor STRICT)
wm_enable_release_optimizations(WindowsMonitor)
if(NOT MSVC)
  # The MinGW linker otherwise keeps a COFF symbol table in the release exe.
  target_link_options(WindowsMonitor PRIVATE $<$<CONFIG:Release>:-s>)
endif()
