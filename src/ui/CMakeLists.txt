add_library(wm_ui STATIC
  flyout.cpp
  flyout_pages.cpp
  flyout_render.cpp
  mini_bar.cpp
  taskbar_bar.cpp
  tray_icon.cpp
  ui_fonts.cpp
  ui_paint.cpp
)

# Presentation code may use the OS-neutral model and platform services, but
# neither collectors nor App's process lifecycle.
target_link_libraries(wm_ui PUBLIC wm_project_options wm_model wm_platform)
target_link_libraries(wm_ui PRIVATE user32 gdi32 gdiplus shell32 ole32 oleaut32 uuid)

wm_apply_compile_options(wm_ui STRICT)
wm_enable_release_optimizations(wm_ui)
