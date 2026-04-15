# Build a Sail program with user-supplied C externs at -O2 and verify
# output against the `// EXPECT:` block embedded in the source file.
# This catches optimization-sensitive C ABI regressions on lbits/byval
# extern calls that do not show up in the default -O0 extern runner.
# Args (set with -D): SAILC, RT, SRC, EXTRA_C, OUT.

include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect(${SRC} EXPECT)

execute_process(
  COMMAND ${SAILC} --cpp -O2 -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --cpp -O2 failed (rc=${rc})")
endif()

execute_process(
  COMMAND clang -O2 -c -I${RT_INCLUDE} ${EXTRA_C} -o ${OUT}.extra.o
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "extra C compile failed")
endif()

execute_process(
  COMMAND clang -O2 -o ${OUT} ${OUT}.o ${OUT}.extra.o ${RT}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "link failed")
endif()

execute_process(
  COMMAND ${OUT}
  OUTPUT_VARIABLE actual
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "binary execution failed (rc=${rc})")
endif()

string(STRIP "${actual}" actual)
if(NOT "${actual}" STREQUAL "${EXPECT}")
  message(FATAL_ERROR "output mismatch:\n  expected: '${EXPECT}'\n  actual:   '${actual}'")
endif()
