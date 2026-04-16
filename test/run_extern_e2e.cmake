# Build a Sail program with user-supplied C externs and verify output
# against the `// EXPECT:` block embedded in the source file.
#
# Args (set with -D): SAILC, RT, SRC, EXTRA_C, OUT.
# Optional: OPT_LEVEL (0 or 2, default 0). At OPT_LEVEL=2 we compile
# sailc with -O2 and build/link the extra C at -O2 too — catches
# optimization-sensitive C ABI regressions on lbits/byval extern calls
# that don't show up at -O0.

include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect(${SRC} EXPECT)

if(NOT DEFINED OPT_LEVEL)
  set(OPT_LEVEL 0)
endif()

set(sailc_opt "")
set(compile_opt "")
if(NOT OPT_LEVEL EQUAL 0)
  set(sailc_opt -O${OPT_LEVEL})
  set(compile_opt -O${OPT_LEVEL})
endif()

execute_process(
  COMMAND ${SAILC} --cpp ${sailc_opt} -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --cpp failed (rc=${rc})")
endif()

execute_process(
  COMMAND clang ${compile_opt} -c -I${RT_INCLUDE} ${EXTRA_C} -o ${OUT}.extra.o
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "extra C compile failed")
endif()

execute_process(
  COMMAND clang -O${OPT_LEVEL} -o ${OUT} ${OUT}.o ${OUT}.extra.o ${RT}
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
