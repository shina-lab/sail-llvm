# End-to-end tests for the Sail compiler.
#
# Each test compiles a .sail file with sailc, runs the resulting binary,
# and compares its stdout against the `// EXPECT:` block embedded at the
# bottom of the source file. The expected output lives next to the code
# instead of in this CMakeLists, so adding a test only requires dropping
# a new <name>.sail file into e2e/ — the glob below picks it up
# automatically. If a matching <name>_impl.c exists alongside it, the
# test is built through the extern runner that links the C harness in.

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/e2e)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/errors)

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

# Auto-discover every .sail file in e2e/. struct_call.sail is registered
# explicitly below — it uses a bespoke runner (run_c_harness.cmake) that
# has nothing to do with the EXPECT-based flow.
file(GLOB _e2e_sail
     CONFIGURE_DEPENDS
     RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/e2e
     ${CMAKE_CURRENT_SOURCE_DIR}/e2e/*.sail)
list(REMOVE_ITEM _e2e_sail struct_call.sail)
list(SORT _e2e_sail)
foreach(_src IN LISTS _e2e_sail)
  get_filename_component(_name ${_src} NAME_WE)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/e2e/${_name}_impl.c)
    add_e2e_test(${_name} EXTRA_C ${_name}_impl.c)
  else()
    add_e2e_test(${_name})
  endif()
endforeach()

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

# End-to-end debug-info test: compiles a sail file with --emit-obj,
# runs llvm-dwarfdump --verify (catches malformed metadata), greps the
# debug-line table for the input source name + multiple distinct lines,
# and resolves sail_main back to the source via addr2line. The single
# strongest signal that the whole DWARF pipeline is wired up correctly.
add_test(NAME di_emit_obj
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/list.sail
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/di_emit_obj.o
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_di_emit_obj.cmake)

# Sail-x86 smoke test (Phase 3 seed). Compiles the full sail-x86
# project with sailc, links it with host_externals.c (memory-backed
# read/write_mem + no-op stubs for ports/MSRs/IRQs) plus the
# auto-generated weak abort stubs from gen_stubs.sh, and runs a
# small fixed number of step()s starting from RIP=0. Skipped
# automatically when ~/sail-x86 is not present.
# --emit-cpp-wrapper plumbing smoke test: invoke sailc on a tiny
# Sail program with --emit-cpp-wrapper, then assert the three
# expected sibling files exist (.h, _wrappers.cpp, .o), the .h
# carries the configured class name and namespace, and the .o still
# defines the sail_main symbol with the state-pointer signature.
# Catches regressions where the driver wrapper-output path drops a
# file or the cpp_emit module changes the metadata layout.
# Compile-only smoke test for the GMP-free sail.h shim. The wrapper
# triple's header pulls sail.h in, so any drift in its surface (a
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

# Class-API end-to-end tests. Reuse a small handful of the e2e
# corpus to prove the wrapper triple round-trips real Sail
# programs through the OCaml-Sail-compatible C++ class API: sailc
# emits foo.h + foo_wrappers.cpp + foo.o; the runner compiles a
# tiny C++ main that instantiates the generated class and calls
# zmain(); the resulting binary's stdout is diffed against the
# // EXPECT: block in the .sail source. Picks scalar-friendly
# tests for now (the wrapper's type emitter handles scalars and
# narrow bits in Phase 3 — aggregate types come later in Phase 5).
function(add_class_api_test name)
  add_test(NAME class_api_${name}
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/${name}.sail
      -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/class_api/${name}
      -DRT_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/../runtime/sail_llvm_rt/include
      -DRT_LIB=$<TARGET_FILE:sail_llvm_rt>
      -DCLASS_NAME=Model_${name}
      -DNAMESPACE=sail_test::${name}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_class_api_e2e.cmake)
endfunction()

add_class_api_test(hello)
add_class_api_test(arith)
add_class_api_test(bits)
add_class_api_test(string_concat)
add_class_api_test(ackermann)
add_class_api_test(checksum)
add_class_api_test(register_array_init)
add_class_api_test(wide_bits_register)
add_class_api_test(bank)
add_class_api_test(register_option)
add_class_api_test(multi_arity_union)

# Sail-x86 smoke tests. After Phase 1's state-pointer refactor the
# harnesses (test/sail_x86/main*.c) reach into the per-instance
# ModelState through `__sail_off_<regname>()` byte-offset accessors
# emitted by sailc, instead of the bare register globals they used
# pre-refactor. Skipped automatically when ~/sail-x86 is absent.
if(EXISTS /home/ruiu/sail-x86/model/x86.sail_project)
  add_test(NAME sail_x86_smoke
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DRT=$<TARGET_FILE:sail_llvm_rt>
      -DPROJECT=/home/ruiu/sail-x86/model/x86.sail_project
      -DSRCDIR=${CMAKE_CURRENT_SOURCE_DIR}/sail_x86
      -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/sail_x86
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_sail_x86_smoke.cmake)
  set_tests_properties(sail_x86_smoke PROPERTIES TIMEOUT 600)

  add_test(NAME sail_x86_pm32_smoke
    COMMAND ${CMAKE_COMMAND}
      -DRT=$<TARGET_FILE:sail_llvm_rt>
      -DSRCDIR=${CMAKE_CURRENT_SOURCE_DIR}/sail_x86
      -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}/sail_x86
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_sail_x86_pm32.cmake)
  set_tests_properties(sail_x86_pm32_smoke PROPERTIES
    TIMEOUT 600
    DEPENDS sail_x86_smoke)
endif()
