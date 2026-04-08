# Compile a Sail file with sailc, run the binary, check stdout matches the
# `// EXPECT:` block embedded at the bottom of the source file.
# Args (set with -D): SAILC, RT, SRC, OUT

include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect(${SRC} EXPECT)

execute_process(
  COMMAND ${SAILC} -v --rt ${RT} -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc failed (rc=${rc})")
endif()

execute_process(
  COMMAND ${OUT}
  OUTPUT_VARIABLE actual
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "binary exit failed (rc=${rc})")
endif()

string(STRIP "${actual}" actual)
if(NOT "${actual}" STREQUAL "${EXPECT}")
  message(FATAL_ERROR "output mismatch:\n  expected: '${EXPECT}'\n  actual:   '${actual}'")
endif()
