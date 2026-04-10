# Compile a Sail source file with sailc, link it with a C harness that
# calls a specific function and verifies its return values. Used by
# tests where the expected output is asserted in C rather than via an
# // EXPECT: block on stdout.

execute_process(
  COMMAND ${SAILC} --emit-obj -o ${OUT}.a ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-obj failed (rc=${rc})")
endif()

execute_process(
  COMMAND clang -O0 -c ${EXTRA_C} -o ${OUT}.harness.o
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "harness compile failed")
endif()

execute_process(
  COMMAND clang -O0 -o ${OUT} ${OUT}.harness.o -Wl,--whole-archive ${OUT}.a -Wl,--no-whole-archive
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "link failed")
endif()

execute_process(
  COMMAND ${OUT}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "binary execution failed (rc=${rc})")
endif()
