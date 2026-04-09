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
