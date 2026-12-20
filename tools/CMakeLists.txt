if(WM_BUILD_PROBE)
  add_executable(wm_probe diagnostics/probe_details.cpp)
  target_link_libraries(wm_probe PRIVATE wm_collectors wm_model)
  wm_apply_compile_options(wm_probe)

  add_executable(wm_temp_probe diagnostics/probe_temperature.cpp)
  target_link_libraries(wm_temp_probe PRIVATE wm_collectors wm_model)
  wm_apply_compile_options(wm_temp_probe)
endif()

if(WM_BUILD_CALIBRATION)
  add_executable(wm_calibrate calibration/calibrate.cpp)
  target_link_libraries(wm_calibrate PRIVATE
    wm_collectors wm_model d3d11 dxgi d3dcompiler winmm)
  wm_apply_compile_options(wm_calibrate)
endif()
