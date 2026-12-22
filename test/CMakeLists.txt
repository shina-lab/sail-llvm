# End-to-end tests for the Sail compiler.
#
# Each test compiles a .sail file with sailc, runs the resulting binary,
# and compares its stdout against the `// EXPECT:` block embedded at the
# bottom of the source file. The expected output lives next to the code
# instead of in this CMakeLists, so adding a test only requires dropping
# a new <name>.sail file into e2e/ — the glob below picks it up
# automatically. If a matching <name>_impl.c or <name>_impl.cpp exists
# alongside it, the test is built through the extern runner that links
# the harness in.

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/e2e)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/errors)

option(SAIL_ENABLE_OFFICIAL_E2E
  "Run stdout-based e2e tests with the upstream Sail compiler too"
  ON)

find_program(SAIL_OFFICIAL NAMES sail)
if(SAIL_ENABLE_OFFICIAL_E2E AND SAIL_OFFICIAL)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  execute_process(
    COMMAND ${SAIL_OFFICIAL} --dir
    OUTPUT_VARIABLE SAIL_OFFICIAL_SHARE_DIR
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  set(SAIL_OFFICIAL_LIB_DIR ${SAIL_OFFICIAL_SHARE_DIR}/lib)
endif()

# add_e2e_test(<name> [EXTRA_C <c-file>] [RUNNER <cmake-script>])
#
# RUNNER defaults to run_e2e.cmake (or run_extern_e2e.cmake when EXTRA_C
# is given). Override it for tests that need a bespoke pipeline — e.g.
# struct_call uses run_c_harness.cmake, which links against a C harness
# that asserts return values directly instead of comparing stdout.
function(add_e2e_test name)
  cmake_parse_arguments(arg "" "EXTRA_C;RUNNER" "" ${ARGN})
  set(_cmd
    ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DRT_INCLUDE=${CMAKE_SOURCE_DIR}/runtime/sail_llvm_rt/include
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/${name}.sail
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/e2e/${name})
  if(arg_EXTRA_C)
    list(APPEND _cmd -DEXTRA_C=${CMAKE_CURRENT_SOURCE_DIR}/e2e/${arg_EXTRA_C})
  endif()
  if(NOT arg_RUNNER)
    if(arg_EXTRA_C)
      set(arg_RUNNER run_extern_e2e.cmake)
    else()
      set(arg_RUNNER run_e2e.cmake)
    endif()
  endif()
  list(APPEND _cmd -P ${CMAKE_CURRENT_SOURCE_DIR}/${arg_RUNNER})
  add_test(NAME e2e_${name} COMMAND ${_cmd})
endfunction()

function(add_official_e2e_test name)
  add_test(NAME official_e2e_${name}
    COMMAND ${CMAKE_COMMAND}
      -DSAIL=${SAIL_OFFICIAL}
      -DSAIL_LIB=${SAIL_OFFICIAL_LIB_DIR}
      -DPython3_EXECUTABLE=${Python3_EXECUTABLE}
      -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/${name}.sail
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/e2e/official_${name}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_official_e2e.cmake)
endfunction()

function(add_official_cpp_harness_test name)
  cmake_parse_arguments(arg "" "EXTRA_CPP;PRESERVE" "" ${ARGN})
  add_test(NAME official_e2e_${name}
    COMMAND ${CMAKE_COMMAND}
      -DSAIL=${SAIL_OFFICIAL}
      -DSAIL_LIB=${SAIL_OFFICIAL_LIB_DIR}
      -DPython3_EXECUTABLE=${Python3_EXECUTABLE}
      -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/${name}.sail
      -DEXTRA_C=${CMAKE_CURRENT_SOURCE_DIR}/e2e/${arg_EXTRA_CPP}
      -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/e2e/official_${name}
      -DOUTPUT_PREFIX=${name}
      -DPRESERVE=${arg_PRESERVE}
      -DCLASS_NAME=Model
      -DNAMESPACE=model
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_official_cpp_harness_e2e.cmake)
endfunction()

# Auto-discover every .sail file in e2e/. struct_call.sail is registered
# explicitly below — it uses a bespoke runner (run_c_harness.cmake) that
# has nothing to do with the EXPECT-based flow.
file(GLOB _e2e_sail
     CONFIGURE_DEPENDS
     RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/e2e
     ${CMAKE_CURRENT_SOURCE_DIR}/e2e/*.sail)
list(REMOVE_ITEM _e2e_sail struct_call.sail extern_option_bits64.sail
     may_throw_alias.sail lbits_byval_callsite_o2.sail wide_bits_out_params.sail)
list(SORT _e2e_sail)
foreach(_src IN LISTS _e2e_sail)
  get_filename_component(_name ${_src} NAME_WE)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/e2e/${_name}_impl.c)
    add_e2e_test(${_name} EXTRA_C ${_name}_impl.c)
  elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/e2e/${_name}_impl.cpp)
    add_e2e_test(${_name} EXTRA_C ${_name}_impl.cpp RUNNER run_c_harness.cmake)
  else()
    add_e2e_test(${_name})
    if(SAIL_ENABLE_OFFICIAL_E2E AND SAIL_OFFICIAL)
      add_official_e2e_test(${_name})
    endif()
  endif()
endforeach()

if(SAIL_ENABLE_OFFICIAL_E2E AND NOT SAIL_OFFICIAL)
  message(STATUS "Upstream Sail compiler not found; official e2e tests disabled")
endif()

if(SAIL_ENABLE_OFFICIAL_E2E AND SAIL_OFFICIAL)
  # Known upstream-Sail behavior mismatches that still need source or
  # adapter work. Keep them in the matrix so ctest exercises them, but
  # don't fail the whole run until the compatibility work lands.
endif()

# Expected-error tests. Each .sail file in errors/ is compiled with
# sailc and required to fail; its `// EXPECT-ERROR:` block lists stderr
# substrings that must appear in order. See run_error.cmake for the
# matching rules. Add a new diagnostic test by dropping a file into
# errors/ — the glob below picks it up automatically.
function(add_error_test name)
  add_test(NAME error_${name}
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DRT=$<TARGET_FILE:sail_llvm_rt>
      -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/errors/${name}.sail
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/errors/${name}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_error.cmake)
endfunction()

file(GLOB _error_sail
     CONFIGURE_DEPENDS
     RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/errors
     ${CMAKE_CURRENT_SOURCE_DIR}/errors/*.sail)
list(SORT _error_sail)
foreach(_src IN LISTS _error_sail)
  get_filename_component(_name ${_src} NAME_WE)
  add_error_test(${_name})
endforeach()

# Self-contained C-harness test: a Sail function constructs a struct and
# returns an int, called from a C main that asserts the value. Uses the
# bespoke run_c_harness.cmake runner because it links a C harness instead
# of comparing stdout against an // EXPECT: block.
add_e2e_test(struct_call EXTRA_C struct_call.c RUNNER run_c_harness.cmake)
add_e2e_test(may_throw_alias EXTRA_C may_throw_alias.cpp RUNNER run_c_harness.cmake)
add_test(NAME e2e_lbits_byval_callsite_o2
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DRT_INCLUDE=${CMAKE_SOURCE_DIR}/runtime/sail_llvm_rt/include
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/lbits_byval_callsite_o2.sail
    -DEXTRA_C=${CMAKE_CURRENT_SOURCE_DIR}/e2e/lbits_byval_callsite_o2_impl.c
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/e2e/lbits_byval_callsite_o2
    -DOPT_LEVEL=2
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_extern_e2e.cmake)
if(SAIL_ENABLE_OFFICIAL_E2E AND SAIL_OFFICIAL)
  add_test(NAME official_e2e_struct_call
    COMMAND ${CMAKE_COMMAND}
      -DSAIL=${SAIL_OFFICIAL}
      -DSAIL_LIB=${SAIL_OFFICIAL_LIB_DIR}
      -DPython3_EXECUTABLE=${Python3_EXECUTABLE}
      -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/struct_call.sail
      -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/e2e/official_struct_call
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_official_struct_call.cmake)
  add_official_cpp_harness_test(base_name_alias_collision
    EXTRA_CPP base_name_alias_collision_impl_official.cpp
    PRESERVE choose)
  add_official_cpp_harness_test(may_throw_alias
    EXTRA_CPP may_throw_alias_impl_official.cpp
    PRESERVE translate)
  add_official_cpp_harness_test(tuple_alias
    EXTRA_CPP tuple_alias_impl.cpp
    PRESERVE words)
  add_official_cpp_harness_test(extern_struct_result
    EXTRA_CPP extern_struct_result_impl.cpp
    PRESERVE execute)
  add_official_cpp_harness_test(extern_exception
    EXTRA_CPP extern_exception_impl.cpp
    PRESERVE execute)
endif()

# SIR source-location plumbing test: invokes sailc --dump-sir -v on a
# small sail file and asserts the output contains source-loc annotations
# referencing the file and at least three distinct line numbers. Catches
# regressions where the per-instruction loc plumbing in sir_build's
# emit chokepoints stops working — the foundation for the DWARF debug
# info pipeline downstream.
add_test(NAME sir_dump_locs
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/list.sail
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_dump_sir_locs.cmake)

# --dump-ast smoke check: file marker, FunDef main, and at least one
# Call expression. Catches regressions where the ast_dump traversal
# silently produces empty output.
add_test(NAME dump_ast
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/hello.sail
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_dump_ast.cmake)

# --dump-sema smoke check: section headers, main entry in the function
# list. Catches regressions where the sema dumper or sorted_view helper
# breaks.
add_test(NAME dump_sema
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/hello.sail
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_dump_sema.cmake)

# DIBuilder scaffolding test: invokes sailc --emit-ll on a simple file
# and asserts the LLVM IR carries a DICompileUnit, the Debug Info /
# Dwarf Version module flags, the sailc producer string, and a DIFile
# referencing the input source. Catches regressions where the codegen
# layer's debug-info setup is lost or its file_for() cache breaks.
add_test(NAME di_scaffold
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/hello.sail
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/di_scaffold.ll
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_di_scaffold.cmake)

# Regression test for the SpecializationCache seed-vs-call-site
# mangling mismatch. See run_no_dup_specs.cmake for the full backstory;
# the short version is that crc.sail used to lower into both `@crc32`
# and `@"crc32$i64_i64_i64_i64"` (two definitions of the same function)
# because the seed pass and call sites disagreed on the mangled name.
add_test(NAME no_dup_specs
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/crc.sail
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/no_dup_specs.ll
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_no_dup_specs.cmake)

# End-to-end debug-info test: compiles a sail file with --cpp,
# runs llvm-dwarfdump --verify (catches malformed metadata), greps the
# debug-line table for the input source name + multiple distinct lines,
# and resolves zmain back to the source via addr2line. The single
# strongest signal that the whole DWARF pipeline is wired up correctly.
add_test(NAME di_emit_obj
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/list.sail
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/di_emit_obj
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_di_emit_obj.cmake)

# --cpp plumbing smoke test: invoke sailc on a tiny
# Sail program with --cpp, then assert the two
# expected sibling files exist (.h, .o), the .h carries the
# configured class name and namespace, and the .o defines the
# zmain symbol with the state-pointer signature.
# Compile-only smoke test for the GMP-free sail.h shim. The wrapper
# header pulls sail.h in, so any drift in its surface (a
# missing macro, a renamed function, an accidental GMP dependency)
# would otherwise surface as a downstream sail-x86 build break. We
# preempt that by compiling a tiny C++ TU that exercises every
# entry point hand-written extern code reaches for and asserting
# nm | grep mpz_ comes back empty.
add_test(NAME sail_h_compile
  COMMAND ${CMAKE_COMMAND}
    -DRT_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/../runtime/sail_llvm_rt/include
    -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/sail_h_probe
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_sail_h_compile.cmake)

add_test(NAME emit_cpp_wrapper_smoke
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/hello.sail
    -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/cpp_wrapper_smoke
    -DRT_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/../runtime/sail_llvm_rt/include
    -DRT_LIB=$<TARGET_FILE:sail_llvm_rt>
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_cpp_wrapper_smoke.cmake)

add_test(NAME emit_cpp_wrapper_smoke_mcpu_native
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/hello.sail
    -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/cpp_wrapper_smoke_mcpu_native
    -DEXTRA_ARGS=--mcpu=native
    -DRT_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/../runtime/sail_llvm_rt/include
    -DRT_LIB=$<TARGET_FILE:sail_llvm_rt>
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_cpp_wrapper_smoke.cmake)

# Class-API end-to-end tests. Reuse a small handful of the e2e
# corpus to prove the wrapper triple round-trips real Sail
# programs through the OCaml-Sail-compatible C++ class API: sailc
# emits foo.h + foo.o; the runner compiles a
# tiny C++ main that instantiates the generated class and calls
# zmain(); the resulting binary's stdout is diffed against the
# // EXPECT: block in the .sail source. Picks scalar-friendly
# tests for now (the wrapper's type emitter handles scalars and
# narrow bits in Phase 3 — aggregate types come later in Phase 5).
function(add_class_api_test name)
  # Detect new harnesses even for previously configured Sail tests.
  file(GLOB _harness CONFIGURE_DEPENDS
       ${CMAKE_CURRENT_SOURCE_DIR}/e2e/${name}_harness.cpp)
  if(_harness)
    set(_harness_arg -DHARNESS=${_harness})
  endif()
  add_test(NAME class_api_${name}
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/${name}.sail
      -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/class_api/${name}
      -DRT_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/../runtime/sail_llvm_rt/include
      -DRT_LIB=$<TARGET_FILE:sail_llvm_rt>
      -DCLASS_NAME=Model_${name}
      -DNAMESPACE=sail_test::${name}
      ${_harness_arg}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_class_api_e2e.cmake)
endfunction()

add_class_api_test(hello)
add_class_api_test(arith)
add_class_api_test(bits)
add_class_api_test(string_concat)
add_class_api_test(ackermann)
add_class_api_test(checksum)
add_class_api_test(let_constants)
add_class_api_test(wide_let_constants)
add_class_api_test(register_array_init)
add_class_api_test(wide_bits_register)
add_class_api_test(wide_bits_out_params)
add_class_api_test(bank)
add_class_api_test(register_option)
add_class_api_test(option_nested)
add_class_api_test(register_option_wide)
add_class_api_test(multi_arity_union)
add_class_api_test(nested_union_types)
add_class_api_test(extern_option_bits64)
add_class_api_test(register_enum)
