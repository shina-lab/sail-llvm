# Smoke-check the --dump-sema flag.
# Args (set with -D): SAILC, SRC

execute_process(
  COMMAND ${SAILC} --dump-sema ${SRC}
  OUTPUT_VARIABLE dump
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --dump-sema failed (rc=${rc})")
endif()

# Section headers from sema_dump.
foreach(section IN ITEMS "globals" "functions")
  if(NOT dump MATCHES "; --- ${section}")
    message(FATAL_ERROR "no \"; --- ${section}\" section header in --dump-sema output")
  endif()
endforeach()

# The function list should mention `main` (declaration order — every
# test file defines main).
if(NOT dump MATCHES "main/")
  message(FATAL_ERROR "no \"main/\" entry in --dump-sema functions section")
endif()
