# Class-API regression runner for a generated C++ model with a user extern
# returning option(bits(64)). This specifically exercises the reverse
# trampoline emitted in the generated header.
#
# Args: SAILC, SRC, OUTDIR, RT_INCLUDE, RT_LIB, CLASS_NAME, NAMESPACE.

include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect(${SRC} EXPECT)

file(MAKE_DIRECTORY ${OUTDIR})
set(_base ${OUTDIR}/${CLASS_NAME})

execute_process(
  COMMAND ${SAILC} --cpp
                   --cpp-class-name ${CLASS_NAME}
                   --cpp-namespace ${NAMESPACE}
                   -o ${_base} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --cpp failed (rc=${rc})")
endif()

file(WRITE ${OUTDIR}/test_main.cpp "
#include \"${CLASS_NAME}.h\"

void ${NAMESPACE}::${CLASS_NAME}::zlookup(struct zoptionzIbzK *rop, uint64_t arg0) {
  rop->kind = Kind_zSomezIbzK;
  uint64_t v = (arg0 == 0x10) ? 0x1234ull : 0x5678ull;
  CREATE_OF(lbits, fbits)(&rop->variants.zSomezIbzK, v, 64, true);
}

int main() {
  ${NAMESPACE}::${CLASS_NAME} m;
  m.zsail_register_init();
  m.zmain();
  return 0;
}
")

execute_process(
  COMMAND clang++ -std=c++23 -O0
                  -I${OUTDIR}
                  -I${RT_INCLUDE}
                  ${OUTDIR}/test_main.cpp
                  ${_base}.o
                  ${RT_LIB}
                  -o ${OUTDIR}/test_bin
  RESULT_VARIABLE rc
  ERROR_VARIABLE _err
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "clang++ link failed (rc=${rc}):\n${_err}")
endif()

execute_process(
  COMMAND ${OUTDIR}/test_bin
  OUTPUT_VARIABLE actual
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "test_bin exit ${rc}:\n${actual}")
endif()

string(STRIP "${actual}" actual)
if(NOT "${actual}" STREQUAL "${EXPECT}")
  message(FATAL_ERROR "output mismatch:\n  expected: '${EXPECT}'\n  actual:   '${actual}'")
endif()
