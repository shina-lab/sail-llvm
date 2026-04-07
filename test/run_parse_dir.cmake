# Run sailc --parse-only on every .sail file in DIR; fail if any fail.
file(GLOB sail_files "${DIR}/*.sail")
set(failed "")
foreach(f ${sail_files})
  execute_process(
    COMMAND ${SAILC} --parse-only ${f}
    OUTPUT_QUIET
    ERROR_QUIET
    RESULT_VARIABLE rc
  )
  if(NOT rc EQUAL 0)
    list(APPEND failed ${f})
  endif()
endforeach()
list(LENGTH sail_files total)
list(LENGTH failed nfailed)
math(EXPR npassed "${total} - ${nfailed}")
message("parse_sail_x86: ${npassed}/${total} files parsed cleanly")
if(failed)
  message(FATAL_ERROR "parse failed for: ${failed}")
endif()
