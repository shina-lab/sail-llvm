# Check that --emit-ll output carries the DIBuilder scaffolding from
# Step 2 of the debug info plan: a DICompileUnit, the Debug Info Version
# module flag, and a DIFile referencing the input source.
#
# Args (set with -D): SAILC, RT, SRC, OUT

execute_process(
  COMMAND ${SAILC} --emit-ll --rt ${RT} -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-ll failed (rc=${rc})")
endif()

file(READ ${OUT} ll)

if(NOT ll MATCHES "DICompileUnit")
  message(FATAL_ERROR "no DICompileUnit found in --emit-ll output")
endif()

if(NOT ll MATCHES "Debug Info Version")
  message(FATAL_ERROR "no \"Debug Info Version\" module flag in --emit-ll output")
endif()

if(NOT ll MATCHES "Dwarf Version")
  message(FATAL_ERROR "no \"Dwarf Version\" module flag in --emit-ll output")
endif()

# The producer should identify sailc so DWARF consumers can tell where
# the metadata came from.
if(NOT ll MATCHES "producer: \"sailc\"")
  message(FATAL_ERROR "DICompileUnit producer is not \"sailc\"")
endif()

# At least one DIFile should reference the input source's basename so
# multi-file projects don't all collapse onto the compile unit's file.
get_filename_component(src_name ${SRC} NAME)
if(NOT ll MATCHES "DIFile.*filename: \"${src_name}\"")
  message(FATAL_ERROR
    "no DIFile referencing ${src_name} in --emit-ll output\n"
    "(expected the per-file DIFile cache to register the input source)")
endif()

# Step 3: every emitted function should have a DISubprogram attached.
# Asserting at least one DISubprogram catches the regression where
# emit_function forgets to call setSubprogram on the llvm::Function.
if(NOT ll MATCHES "DISubprogram")
  message(FATAL_ERROR "no DISubprogram in --emit-ll output")
endif()
# Also check that the DISubprogram references a real source line, not
# the synthetic line 1 fallback. The hello.sail input has its body on
# line 2 or beyond, so a value > 1 should always appear.
if(NOT ll MATCHES "DISubprogram.*line: [2-9]")
  message(FATAL_ERROR
    "DISubprogram line numbers all collapsed to 1 — the function-loc\n"
    "fallback is firing, which usually means SInstr.loc isn't being\n"
    "populated for any of the function's instructions.")
endif()
