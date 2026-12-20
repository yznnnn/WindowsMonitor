add_library(wm_ui STATIC
  flyout.cpp
  mini_bar.cpp
  taskbar_bar.cpp
  tray_icon.cpp
  ui_fonts.cpp
  ui_paint.cpp
)

# Presentation code may use core data and platform services, but not App's
# process lifecycle. The dependency graph is one-way: ui -> platform/core.
target_link_libraries(wm_ui PUBLIC wm_project_options wm_core wm_platform)
target_link_libraries(wm_ui PRIVATE user32 gdi32 gdiplus shell32 ole32 oleaut32 uuid)

wm_apply_compile_options(wm_ui STRICT)
wm_enable_release_optimizations(wm_ui)
