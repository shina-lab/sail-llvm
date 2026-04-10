# End-to-end debug-info test for Step 4 of the debug info plan.
# Compiles a sail file with --emit-obj, then asserts:
#   1. llvm-dwarfdump --verify reports no errors (catches malformed
#      DISubprogram / DILocation / scope mismatches).
#   2. The debug-line table mentions the input source filename, and
#      at least two distinct source lines appear (catches a regression
#      that collapses every instruction's loc to the same line).
#   3. addr2line resolves the address of sail_main back to the input
#      source file.
#
# Args (set with -D): SAILC, RT, SRC, OUT

execute_process(
  COMMAND ${SAILC} --emit-obj --rt ${RT} -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-obj failed (rc=${rc})")
endif()

find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump)
if(NOT LLVM_DWARFDUMP)
  message(FATAL_ERROR "llvm-dwarfdump not found on PATH")
endif()

# (1) verify
execute_process(
  COMMAND ${LLVM_DWARFDUMP} --verify ${OUT}
  OUTPUT_VARIABLE verify_out
  ERROR_VARIABLE verify_out
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR
    "llvm-dwarfdump --verify failed:\n${verify_out}")
endif()
if(NOT verify_out MATCHES "No errors")
  message(FATAL_ERROR
    "llvm-dwarfdump --verify did not report \"No errors\":\n${verify_out}")
endif()

# (2) line-table mentions our source and has multiple distinct lines.
get_filename_component(src_name ${SRC} NAME)
execute_process(
  COMMAND ${LLVM_DWARFDUMP} --debug-line ${OUT}
  OUTPUT_VARIABLE line_out
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "llvm-dwarfdump --debug-line failed (rc=${rc})")
endif()
if(NOT line_out MATCHES "${src_name}")
  message(FATAL_ERROR "line table doesn't mention ${src_name}:\n${line_out}")
endif()
# Pull out the per-row line numbers and assert at least two distinct
# values appear. The line-table layout is: address line column file
# isa discriminator ... where line is the second numeric column.
string(REGEX MATCHALL "0x[0-9a-f]+ +[0-9]+ +[0-9]+" rows "${line_out}")
set(distinct_lines "")
foreach(row IN LISTS rows)
  string(REGEX MATCH "0x[0-9a-f]+ +([0-9]+)" _ "${row}")
  if(CMAKE_MATCH_1 AND NOT CMAKE_MATCH_1 STREQUAL "0")
    list(APPEND distinct_lines ${CMAKE_MATCH_1})
  endif()
endforeach()
list(REMOVE_DUPLICATES distinct_lines)
list(LENGTH distinct_lines n_distinct)
if(n_distinct LESS 2)
  message(FATAL_ERROR
    "line table has fewer than 2 distinct line numbers (${distinct_lines}),\n"
    "which usually means SInstr.loc collapsed onto a single line.")
endif()

# (3) addr2line resolves sail_main to the input source.
find_program(ADDR2LINE NAMES addr2line)
if(NOT ADDR2LINE)
  message(WARNING "addr2line not found; skipping resolution check")
else()
  execute_process(
    COMMAND nm ${OUT}
    OUTPUT_VARIABLE nm_out
  )
  string(REGEX MATCH "([0-9a-f]+) T sail_main" _ "${nm_out}")
  if(NOT CMAKE_MATCH_1)
    message(FATAL_ERROR "couldn't find sail_main in object symbol table")
  endif()
  set(addr "0x${CMAKE_MATCH_1}")
  execute_process(
    COMMAND ${ADDR2LINE} -e ${OUT} -f ${addr}
    OUTPUT_VARIABLE a2l_out
  )
  if(NOT a2l_out MATCHES "${src_name}")
    message(FATAL_ERROR
      "addr2line did not resolve sail_main to ${src_name}:\n${a2l_out}")
  endif()
endif()
