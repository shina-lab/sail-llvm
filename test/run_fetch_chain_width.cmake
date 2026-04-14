include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect(${SRC} EXPECT)

execute_process(
  COMMAND ${SAILC} --cpp -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --cpp failed (rc=${rc})")
endif()

execute_process(
  COMMAND clang++ -std=c++23 -O0
          -I${RT_INCLUDE}
          ${OUT}.o
          ${RT}
          -o ${OUT}.bin
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "link failed (rc=${rc})")
endif()

execute_process(
  COMMAND ${OUT}.bin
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

execute_process(
  COMMAND objdump -dr ${OUT}.o
  OUTPUT_VARIABLE dump
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "objdump failed (rc=${rc})")
endif()

string(REGEX MATCH "R_X86_64_PLT32[^\n]*zread_mem_linearz4B64_i128z4R8" hit_r8 "${dump}")
if(NOT hit_r8)
  message(FATAL_ERROR "expected fetch chain to reference zread_mem_linear R8 specialization")
endif()

string(REGEX MATCH "R_X86_64_PLT32[^\n]*zread_mem_linearz4B64_i128z4R1" hit_r1 "${dump}")
if(hit_r1)
  message(FATAL_ERROR "unexpected fetch chain reference to zread_mem_linear R1 specialization")
endif()
