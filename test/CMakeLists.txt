# End-to-end smoke tests for the Phase 1 vertical slice.
#
# Each e2e test compiles a .sail file with sailc, runs the resulting
# binary, and compares its stdout against the `// EXPECT:` block embedded
# at the bottom of the source file. The expected output lives next to the
# code instead of in this CMakeLists, so adding a test only requires
# dropping a new <name>.sail file into e2e/ — the glob below picks it up
# automatically. If a matching <name>_impl.c exists alongside it, the
# test is built through the extern runner that links the C harness in.

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/e2e)

# add_e2e_test(<name> [EXTRA_C <c-file>] [RUNNER <cmake-script>])
#
# RUNNER defaults to run_e2e.cmake (or run_extern_e2e.cmake when EXTRA_C
# is given). Override it for tests that need a bespoke pipeline — e.g.
# struct_call uses run_x86_call.cmake, which links against a C harness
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
# explicitly inside the sail-x86 block below — it uses a bespoke runner
# (run_x86_call.cmake) that has nothing to do with the EXPECT-based flow.
file(GLOB _e2e_sail RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/e2e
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

# Phase 2 milestone: every .sail file in sail-x86's model/ must parse
# without error under --parse-only. Locks in the parser coverage we've
# achieved against regression.
if(EXISTS /home/ruiu/sail-x86/model)
  add_test(
    NAME parse_sail_x86
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DDIR=/home/ruiu/sail-x86/model
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_parse_dir.cmake
  )
  # Phase 2 deliverable: end-to-end --check on the project file.
  add_test(
    NAME check_sail_x86_project
    COMMAND $<TARGET_FILE:sailc> --check /home/ruiu/sail-x86/model/x86.sail_project
  )
  # Codegen at least one real sail-x86 file to LLVM IR and verify
  # that llc accepts the result. Locks in the bridge between the
  # type system, monomorphisation, and the LLVM emitter.
  add_test(
    NAME codegen_core_types
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DSRC=/home/ruiu/sail-x86/model/core_types.sail
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/core_types.ll
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_codegen_check.cmake
  )
  # Call a sail-defined function (with struct construction + getters)
  # from a C harness that just reads an int. Demonstrates calling
  # sailc-compiled code from external C without having to match LLVM
  # struct layout on the C side.
  add_e2e_test(struct_call EXTRA_C struct_call.c RUNNER run_x86_call.cmake)
  # Phase 3 milestone: end-to-end LLVM IR generation for the entire
  # 25k-line sail-x86 spec, validated by llc.
  add_test(
    NAME codegen_sail_x86_project
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DSRC=/home/ruiu/sail-x86/model/x86.sail_project
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/sail_x86_full.ll
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_codegen_check.cmake
  )
  # Final pipeline check: sailc + llc + clang link (with auto-stubs
  # for the ~200 undefined platform/builtin symbols sail-x86 expects
  # from its emu-shared/ harness) and then runs the binary. Proves
  # the generated IR makes it through every step of the toolchain.
  add_test(
    NAME link_sail_x86_project
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DRT=$<TARGET_FILE:sail_llvm_rt>
      -DSRC=/home/ruiu/sail-x86/model/x86.sail_project
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/sail_x86_bin
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_link_check.cmake
  )
endif()
