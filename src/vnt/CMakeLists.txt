add_library(wm_vnt STATIC
  vnt_api.cpp
  vnt_client.cpp
  vnt_payload.cpp
  vnt_service.cpp
  vnt_store.cpp
)

# The VNT adapter layer wraps the embedded vnt2_web process and its loopback
# HTTP API. It only depends on the pure model and never on UI/platform code.
target_link_libraries(wm_vnt PUBLIC wm_model wm_project_options)
target_link_libraries(wm_vnt PRIVATE winhttp bcrypt advapi32 shell32 user32)

wm_apply_compile_options(wm_vnt STRICT)
wm_enable_release_optimizations(wm_vnt)
