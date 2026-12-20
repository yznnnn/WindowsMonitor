add_library(wm_core STATIC
  details.cpp
  format.cpp
  hardware_info.cpp
  history.cpp
  metrics.cpp
  network.cpp
  sampling_policy.cpp
  sampler.cpp
  temperature_client.cpp
  temperature_payload.cpp
  thermal.cpp
  view_model.cpp
)
target_link_libraries(wm_core PUBLIC
  wm_project_options
  psapi pdh dxgi ole32 oleaut32 wbemuuid shell32 iphlpapi ws2_32 setupapi bcrypt
)

wm_apply_compile_options(wm_core STRICT)
wm_enable_release_optimizations(wm_core)
