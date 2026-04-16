# End-to-end class-API test runner.
#
# Drives sailc through --cpp, then compiles a tiny C++
# main that instantiates the generated class and calls `zmain()`.
# Runs the resulting binary and compares stdout against the
# `// EXPECT:` block embedded in the .sail source — the same
# convention run_e2e.cmake uses for the standalone-binary path. The
# header contains inline method definitions so no separate
# _wrappers.cpp is needed.
#
# Args (set with -D): SAILC, SRC, OUTDIR, RT_INCLUDE, RT_LIB,
#                     CLASS_NAME, NAMESPACE.
# Optional: HARNESS — path to a user-supplied C++ main instead of the
# default one generated here. Tests whose generated class exposes an
# unresolved extern use this to supply an out-of-line definition that
# completes the class.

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

if(HARNESS)
  set(_main_src ${HARNESS})
else()
  # Tiny default C++ main: instantiate the generated class and invoke
  # its `zmain()` method (the OCaml-Sail-mangled name for Sail's
  # `main`). Every Sail e2e program has a top-level main, so the same
  # harness works across the corpus without per-test customisation.
  set(_main_src ${OUTDIR}/test_main.cpp)
  file(WRITE ${_main_src} "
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
endif()

execute_process(
  COMMAND clang++ -std=c++23 -O0
                  -I${OUTDIR}
                  -I${RT_INCLUDE}
                  ${_main_src}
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
