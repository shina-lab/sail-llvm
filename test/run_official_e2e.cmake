# Compile a Sail file with the upstream Sail compiler, run the binary,
# and compare stdout against the source file's `// EXPECT:` block.
# Args (set with -D): SAIL, SAIL_LIB, SRC, OUT

include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect(${SRC} EXPECT)

get_filename_component(_outdir ${OUT} DIRECTORY)
file(MAKE_DIRECTORY ${_outdir})

if(NOT EXISTS ${SAIL})
  message(STATUS "Skipping official Sail e2e for ${SRC}: sail executable not found")
  return()
endif()

execute_process(
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/prepare_official_sail.py
          ${SRC} ${OUT}.prepared.sail
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail source preparation failed")
endif()

execute_process(
  COMMAND ${SAIL} -c -o ${OUT} ${OUT}.prepared.sail
  RESULT_VARIABLE rc
  ERROR_VARIABLE sail_stderr
)
if(NOT rc EQUAL 0)
  message(STATUS
    "Skipping official Sail e2e for ${SRC}: upstream sail rejected the source\n${sail_stderr}")
  return()
endif()

execute_process(
  COMMAND clang -O0
          -I${SAIL_LIB}
          ${OUT}.c
          ${SAIL_LIB}/sail.c
          ${SAIL_LIB}/rts.c
          ${SAIL_LIB}/sail_failure.c
          ${SAIL_LIB}/elf.c
          ${SAIL_LIB}/cJSON.c
          -lgmp
          -lz
          -o ${OUT}.bin
  RESULT_VARIABLE rc
  ERROR_VARIABLE clang_stderr
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail link failed for ${SRC}:\n${clang_stderr}")
endif()

execute_process(
  COMMAND ${OUT}.bin
  OUTPUT_VARIABLE actual
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail binary execution failed (rc=${rc})")
endif()

string(STRIP "${actual}" actual)
if(NOT "${actual}" STREQUAL "${EXPECT}")
  message(FATAL_ERROR "output mismatch:\n  expected: '${EXPECT}'\n  actual:   '${actual}'")
endif()
