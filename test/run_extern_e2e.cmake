# Build a Sail program with user-supplied C externs and verify output
# against the `// EXPECT:` block embedded in the source file.
# Args (set with -D): SAILC, RT, SRC, EXTRA_C, OUT.

include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect(${SRC} EXPECT)

execute_process(
  COMMAND ${SAILC} --emit-obj -o ${OUT}.a ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-obj failed (rc=${rc})")
endif()

execute_process(
  COMMAND clang -c -I${RT_INCLUDE} ${EXTRA_C} -o ${OUT}.extra.o
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "extra C compile failed")
endif()

execute_process(
  COMMAND clang -O0 -o ${OUT} ${OUT}.extra.o -Wl,--whole-archive ${OUT}.a -Wl,--no-whole-archive ${RT}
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
