add_executable(wm_model_tests test_core.cpp)
target_link_libraries(wm_model_tests PRIVATE wm_model)
target_compile_definitions(wm_model_tests PRIVATE WM_TEST_MODEL_ONLY=1)

wm_apply_compile_options(wm_model_tests)
add_test(NAME wm_model_tests COMMAND wm_model_tests)

add_executable(wm_tests test_core.cpp)
target_link_libraries(wm_tests PRIVATE wm_collectors wm_vnt wm_model)
wm_apply_compile_options(wm_tests)
add_test(NAME wm_tests COMMAND wm_tests)

add_test(
  NAME wm_layering
  COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_layering.cmake")

# Keep the embedded-payload extraction test self-contained in the build tree.
# This also keeps ctest working when the system temp directory is less
# permissive than the build directory (for example in a confined runner).
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/tmp")
set_tests_properties(wm_tests PROPERTIES
  ENVIRONMENT "TEMP=${CMAKE_BINARY_DIR}/tmp;TMP=${CMAKE_BINARY_DIR}/tmp")
