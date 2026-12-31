# Optional temperature helper. It is a small .NET Framework executable because
# LibreHardwareMonitorLib exposes the sensor access needed for CPU/GPU
# temperatures. The main application stays native and never loads these DLLs.
#
# Call wm_enable_embedded_sensorhost() after the targets have been created:
#   WindowsMonitor  always embeds the helper when csc.exe is available
#   wm_temp_probe   also embeds it for standalone diagnostics
#   wm_tests        also embeds it when WM_HAVE_EMBEDDED_SENSORHOST is checked

function(wm_enable_embedded_sensorhost)
  set(WM_SENSORHOST_CSC "$ENV{SystemRoot}/Microsoft.NET/Framework64/v4.0.30319/csc.exe")
  if(EXISTS "${WM_SENSORHOST_CSC}")
    get_filename_component(WM_SENSORHOST_CSC_DIR "${WM_SENSORHOST_CSC}" DIRECTORY)
    set(WM_SENSORHOST_BUILD_DIR "${CMAKE_BINARY_DIR}/sensorhost")
    set(WM_SENSORHOST_EXE "${WM_SENSORHOST_BUILD_DIR}/WindowsMonitor.SensorHost.exe")
    set(WM_PAYLOAD_RESOURCE "${WM_GENERATED_DIR}/temperature_payload.rc")

    # csc.exe misparses forward-slash source paths, and the Makefile
    # generators rewrite command-line paths to forward slashes. Pass a
    # response file with native paths instead.
    string(REPLACE "/" "\\" WM_SENSORHOST_SOURCE_RSP "${PROJECT_SOURCE_DIR}/src/sensorhost/SensorHost.cs")
    string(REPLACE "/" "\\" WM_SENSORHOST_LHM_RSP "${PROJECT_SOURCE_DIR}/third_party/librehardwaremonitor/LibreHardwareMonitorLib.dll")
    string(REPLACE "/" "\\" WM_SENSORHOST_HID_RSP "${PROJECT_SOURCE_DIR}/third_party/librehardwaremonitor/HidSharp.dll")
    string(REPLACE "/" "\\" WM_SENSORHOST_SM_RSP "${WM_SENSORHOST_CSC_DIR}/System.Management.dll")
    string(REPLACE "/" "\\" WM_SENSORHOST_EXE_RSP "${WM_SENSORHOST_EXE}")
    set(WM_SENSORHOST_RSP "${WM_SENSORHOST_BUILD_DIR}/SensorHost.rsp")
    file(WRITE "${WM_SENSORHOST_RSP}"
      "/nologo\n"
      "/target:winexe\n"
      "/platform:x64\n"
      "/optimize+\n"
      "/r:${WM_SENSORHOST_LHM_RSP}\n"
      "/r:${WM_SENSORHOST_HID_RSP}\n"
      "/r:${WM_SENSORHOST_SM_RSP}\n"
      "/out:${WM_SENSORHOST_EXE_RSP}\n"
      "${WM_SENSORHOST_SOURCE_RSP}\n"
    )
    file(MAKE_DIRECTORY "${WM_SENSORHOST_BUILD_DIR}")

    # LibreHardwareMonitorLib 0.9.6 (net472/win-x64) plus the minimal dependency
    # closure used by the CPU/GPU-only helper. Keep this list in sync with
    # kPayloadSpecs in src/core/temperature_payload.cpp.
    set(WM_LHM_RUNTIME_DIR "${PROJECT_SOURCE_DIR}/third_party/librehardwaremonitor")
    set(WM_LHM_FILES
      LibreHardwareMonitorLib.dll
      HidSharp.dll
      DiskInfoToolkit.dll
      RAMSPDToolkit-NDD.dll
      BlackSharp.Core.dll
      System.Memory.dll
      System.Buffers.dll
      System.Numerics.Vectors.dll
      System.Runtime.CompilerServices.Unsafe.dll
      System.Security.AccessControl.dll
      System.Security.Principal.Windows.dll
      System.Threading.AccessControl.dll
    )
    set(WM_LHM_SOURCE_PATHS "")
    set(WM_SENSORHOST_RUNTIME_FILES "${WM_SENSORHOST_EXE}")
    foreach(_wm_lhm_file IN LISTS WM_LHM_FILES)
      list(APPEND WM_LHM_SOURCE_PATHS "${WM_LHM_RUNTIME_DIR}/${_wm_lhm_file}")
      configure_file("${WM_LHM_RUNTIME_DIR}/${_wm_lhm_file}"
                     "${WM_SENSORHOST_BUILD_DIR}/${_wm_lhm_file}" COPYONLY)
      list(APPEND WM_SENSORHOST_RUNTIME_FILES "${WM_SENSORHOST_BUILD_DIR}/${_wm_lhm_file}")
    endforeach()

    add_custom_command(
      OUTPUT "${WM_SENSORHOST_EXE}"
      COMMAND "${WM_SENSORHOST_CSC}" "@SensorHost.rsp"
      WORKING_DIRECTORY "${WM_SENSORHOST_BUILD_DIR}"
      DEPENDS
        "${PROJECT_SOURCE_DIR}/src/sensorhost/SensorHost.cs"
        ${WM_LHM_SOURCE_PATHS}
        "${WM_SENSORHOST_RSP}"
      COMMENT "Compiling WindowsMonitor.SensorHost"
      VERBATIM
    )
    add_custom_target(sensorhost ALL DEPENDS "${WM_SENSORHOST_EXE}")
    add_dependencies(WindowsMonitor sensorhost)
    if(TARGET wm_temp_probe)
      add_dependencies(wm_temp_probe sensorhost)
    endif()
    if(TARGET wm_tests)
      add_dependencies(wm_tests sensorhost)
    endif()

    # The release artifact is one executable: the temperature helper and its
    # managed dependencies are embedded as RCDATA and extracted only on demand.
    set(WM_PAYLOAD_RC_LINES "")
    set(_wm_payload_resource_id 301)
    foreach(_wm_runtime_file IN LISTS WM_SENSORHOST_RUNTIME_FILES)
      file(TO_CMAKE_PATH "${_wm_runtime_file}" _wm_runtime_file_cmake)
      string(APPEND WM_PAYLOAD_RC_LINES
             "${_wm_payload_resource_id} RCDATA \"${_wm_runtime_file_cmake}\"\n")
      math(EXPR _wm_payload_resource_id "${_wm_payload_resource_id}+1")
    endforeach()
    # Re-run configure when the helper sources change so the resource script
    # below gets a fresh timestamp in the same build invocation. Without this
    # (and because configure_file keeps the old mtime when the generated text
    # is unchanged, while OBJECT_DEPENDS is not honoured for generated sources
    # by every generator) a rebuilt SensorHost.exe left stale payload bytes
    # embedded in incremental builds.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
      "${PROJECT_SOURCE_DIR}/src/sensorhost/SensorHost.cs"
      ${WM_LHM_SOURCE_PATHS})
    configure_file("${PROJECT_SOURCE_DIR}/cmake/temperature_payload.rc.in"
                   "${WM_PAYLOAD_RESOURCE}" @ONLY)
    file(TOUCH "${WM_PAYLOAD_RESOURCE}")
    target_sources(WindowsMonitor PRIVATE "${WM_PAYLOAD_RESOURCE}")
    if(TARGET wm_temp_probe)
      target_sources(wm_temp_probe PRIVATE "${WM_PAYLOAD_RESOURCE}")
    endif()
    if(TARGET wm_tests)
      target_sources(wm_tests PRIVATE "${WM_PAYLOAD_RESOURCE}")
      target_compile_definitions(wm_tests PRIVATE WM_HAVE_EMBEDDED_SENSORHOST=1)
    endif()
  elseif(WM_REQUIRE_SENSORHOST)
    message(FATAL_ERROR
      "WM_REQUIRE_SENSORHOST=ON, but the .NET Framework C# compiler was not found at "
      "${WM_SENSORHOST_CSC}; the temperature helper cannot be embedded")
  else()
    message(WARNING
      "C# compiler not found; WindowsMonitor.SensorHost will not be embedded "
      "(set WM_REQUIRE_SENSORHOST=ON to make this a configure error)")
  endif()
endfunction()
