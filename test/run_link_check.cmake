# Compile a Sail file end-to-end through sailc, llc, and clang
# (with stubs for external symbols) and run the resulting binary.
# Args (set with -D): SAILC, RT, SRC, OUT.

execute_process(
  COMMAND ${SAILC} --emit-ll -o ${OUT}.ll ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-ll failed (rc=${rc})")
endif()

# Compile to object. -O2 (rather than -O0) so the optimisation pipeline
# actually runs over the IR — that's the strict sanity check that the old
# codegen_sail_x86_project test used to provide.
execute_process(
  COMMAND llc -O2 -filetype=obj -relocation-model=pic -o ${OUT}.o ${OUT}.ll
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "llc failed")
endif()

# Collect missing symbols from a trial link, generate stub assembly,
# build them, then link a runnable binary.
execute_process(
  COMMAND clang -O0 -o ${OUT} ${OUT}.o ${RT}
  ERROR_VARIABLE link_err
  RESULT_VARIABLE link_rc
)
if(NOT link_rc EQUAL 0)
  # Extract undefined symbols and emit assembly stubs.
  string(REGEX MATCHALL "undefined reference to `[a-zA-Z_][a-zA-Z0-9_]*'" missing "${link_err}")
  set(stub_src "")
  set(seen_str "|")
  foreach(m ${missing})
    string(REGEX REPLACE "undefined reference to `(.*)'" "\\1" name "${m}")
    string(FIND "${seen_str}" "|${name}|" idx)
    if(idx EQUAL -1)
      string(APPEND seen_str "${name}|")
      string(APPEND stub_src ".global ${name}\n.type ${name}, @function\n${name}:\n  xorq %rax, %rax\n  retq\n")
    endif()
  endforeach()
  file(WRITE ${OUT}.stubs.s "${stub_src}")
  execute_process(
    COMMAND clang -c ${OUT}.stubs.s -o ${OUT}.stubs.o
    RESULT_VARIABLE rc
  )
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "stub assembly failed")
  endif()
  execute_process(
    COMMAND clang -O0 -o ${OUT} ${OUT}.o ${OUT}.stubs.o ${RT}
    RESULT_VARIABLE rc
  )
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "final link failed")
  endif()
endif()

execute_process(
  COMMAND ${OUT}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "binary execution failed (rc=${rc})")
endif()
