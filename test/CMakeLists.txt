# End-to-end smoke tests for the Phase 1 vertical slice.

# Run hello.sail through sailc, then run the resulting binary, then
# compare its stdout against the golden file.
add_test(
  NAME e2e_hello
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/hello.sail
    -DEXPECT=hello,\ sail-llvm
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/hello
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)
