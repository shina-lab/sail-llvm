# Smoke test for sailc --emit-cpp-wrapper.
#
# Compiles a tiny .sail file with custom --cpp-class-name /
# --cpp-namespace, then asserts the three sibling outputs exist
# (.h, _wrappers.cpp, .o), the .h carries the requested class name
# and namespace, and the .o still defines `sail_main` (the
# state-pointer entry point) so the codegen path is unaffected.
#
# Args (set with -D): SAILC, SRC, OUTDIR

file(MAKE_DIRECTORY ${OUTDIR})
set(_base ${OUTDIR}/MyModel)

execute_process(
  COMMAND ${SAILC} --emit-cpp-wrapper
                   --cpp-class-name MyModel
                   --cpp-namespace my::ns
                   --cpp-derive-from "public Base"
                   -o ${_base} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-cpp-wrapper failed (rc=${rc})")
endif()

foreach(_f ${_base}.h ${_base}.o ${_base}_wrappers.cpp)
  if(NOT EXISTS ${_f})
    message(FATAL_ERROR "missing output ${_f}")
  endif()
endforeach()

file(READ ${_base}.h _h)
if(NOT _h MATCHES "namespace my::ns")
  message(FATAL_ERROR ".h missing namespace 'my::ns'")
endif()
if(NOT _h MATCHES "class MyModel")
  message(FATAL_ERROR ".h missing class 'MyModel'")
endif()
if(NOT _h MATCHES "public ModelState")
  message(FATAL_ERROR ".h missing 'public ModelState' base")
endif()
if(NOT _h MATCHES "public Base")
  message(FATAL_ERROR ".h missing user-supplied base 'public Base'")
endif()

# Confirm the .o still exposes sail_main with the new state-pointer
# signature. We can't read C++ argument types from nm, but we can at
# least verify the symbol is present (the state-pointer refactor
# from Phase 1 would have removed any per-register globals).
execute_process(
  COMMAND nm ${_base}.o
  OUTPUT_VARIABLE _nm
  RESULT_VARIABLE _rc
)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "nm failed on ${_base}.o")
endif()
if(NOT _nm MATCHES "sail_main")
  message(FATAL_ERROR ".o missing sail_main symbol")
endif()
if(NOT _nm MATCHES "__sail_state_size")
  message(FATAL_ERROR ".o missing __sail_state_size symbol")
endif()

# End-to-end compile+link+run check: write a tiny C++ main that
# instantiates the generated class, calls the entry method, and
# links the wrappers.cpp + .o + runtime library + sail.h shim into
# a real binary. Validates that the wrapper text is valid C++ that
# binds correctly to the .o symbols (asm-labels, ModelState
# casting, the sail.h scalar typedefs, etc.).
file(WRITE ${OUTDIR}/test_main.cpp "
#include \"MyModel.h\"
int main() {
  my::ns::MyModel m;
  m.zmain();
  return 0;
}
")

# Stub for the user-supplied base class. The wrapper smoke test
# passes --cpp-derive-from \"public Base\", so the C++ compile
# needs *some* `Base` to actually exist. Make it empty.
file(WRITE ${OUTDIR}/Base.h "
struct Base {};
")

execute_process(
  COMMAND clang++ -std=c++23 -O0
                  -I${OUTDIR}
                  -I${RT_INCLUDE}
                  -include ${OUTDIR}/Base.h
                  ${OUTDIR}/test_main.cpp
                  ${_base}_wrappers.cpp
                  ${_base}.o
                  ${RT_LIB}
                  -o ${OUTDIR}/test_bin
  RESULT_VARIABLE _rc
  ERROR_VARIABLE  _err
  OUTPUT_VARIABLE _out
)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "wrapper compile/link failed (rc=${_rc}):\n${_err}\n${_out}")
endif()

execute_process(
  COMMAND ${OUTDIR}/test_bin
  RESULT_VARIABLE _rc
  OUTPUT_VARIABLE _out
)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "wrapper test_bin exit ${_rc}, output:\n${_out}")
endif()
