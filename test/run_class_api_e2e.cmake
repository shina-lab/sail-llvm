# End-to-end class-API test runner.
#
# Drives sailc through --emit-cpp-wrapper, then compiles a tiny C++
# main that instantiates the generated class and calls `zmain()`.
# Runs the resulting binary and compares stdout against the
# `// EXPECT:` block embedded in the .sail source — the same
# convention run_e2e.cmake uses for the standalone-binary path. The
# point is to prove the wrapper triple round-trips a real Sail
# program end-to-end (header parses, wrappers.cpp links, .o
# resolves, runtime entry hits zmain) for any e2e file the runner
# is pointed at.
#
# Args (set with -D): SAILC, SRC, OUTDIR, RT_INCLUDE, RT_LIB,
#                     CLASS_NAME, NAMESPACE.

include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect(${SRC} EXPECT)

file(MAKE_DIRECTORY ${OUTDIR})
set(_base ${OUTDIR}/${CLASS_NAME})

execute_process(
  COMMAND ${SAILC} --emit-cpp-wrapper
                   --cpp-class-name ${CLASS_NAME}
                   --cpp-namespace ${NAMESPACE}
                   -o ${_base} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-cpp-wrapper failed (rc=${rc})")
endif()

# Tiny C++ main: instantiate the generated class and invoke its
# `zmain()` method (the OCaml-Sail-mangled name for Sail's `main`).
# Every Sail e2e program has a top-level main, so the same harness
# works across the corpus without per-test customisation.
file(WRITE ${OUTDIR}/test_main.cpp "
#include \"${CLASS_NAME}.h\"
int main() {
  ${NAMESPACE}::${CLASS_NAME} m;
  // Sail's `register R = E` initializers compile into a generated
  // sail_register_init function. The standalone runtime calls it
  // through rt_main; the class API has to do the same explicitly
  // so registers come up holding their declared initial values.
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
                  ${_base}_wrappers.cpp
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
