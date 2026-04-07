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

# Phase 2 milestone: every .sail file in sail-x86's model/ must parse
# without error under --parse-only. Locks in the parser coverage we've
# achieved against regression.
if(EXISTS /home/ruiu/sail-x86/model)
  add_test(
    NAME parse_sail_x86
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DDIR=/home/ruiu/sail-x86/model
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_parse_dir.cmake
  )
endif()
