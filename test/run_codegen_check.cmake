# Run sailc to emit textual LLVM IR for the given Sail source, then
# pass it through llc to verify the IR is well-formed. Args (set with
# -D): SAILC, SRC, OUT.

execute_process(
  COMMAND ${SAILC} --emit-ll -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-ll failed (rc=${rc})")
endif()

execute_process(
  COMMAND llc -filetype=null -relocation-model=pic ${OUT}
  RESULT_VARIABLE rc
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "llc rejected ${OUT}:\n${err}")
endif()
