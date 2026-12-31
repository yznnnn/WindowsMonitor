add_library(wm_model STATIC
  format.cpp
  history.cpp
  interface_metric.cpp
  json.cpp
  metrics.cpp
  sampling_policy.cpp
  settings_update.cpp
  thermal.cpp
  tray_tooltip.cpp
  view_model.cpp
  vnt_profile.cpp
  vnt_state.cpp
)
target_link_libraries(wm_model PUBLIC wm_project_options)

wm_apply_compile_options(wm_model STRICT)
wm_enable_release_optimizations(wm_model)

add_library(wm_collectors STATIC
  details.cpp
  hardware_info.cpp
  network.cpp
  network_control.cpp
  sampler.cpp
  temperature_client.cpp
  temperature_payload.cpp
)
target_link_libraries(wm_collectors PUBLIC wm_model wm_project_options)
target_link_libraries(wm_collectors PRIVATE
  psapi pdh dxgi ole32 oleaut32 wbemuuid shell32 iphlpapi ws2_32 setupapi bcrypt advapi32
)

wm_apply_compile_options(wm_collectors STRICT)
wm_enable_release_optimizations(wm_collectors)
