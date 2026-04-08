# Check that --dump-sir -v annotates instructions with source locations.
# Catches regressions where the SInstr loc plumbing through sir_build's
# emit chokepoints stops working.
#
# Args (set with -D): SAILC, SRC

execute_process(
  COMMAND ${SAILC} --dump-sir -v ${SRC}
  OUTPUT_VARIABLE dump
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --dump-sir -v failed (rc=${rc})")
endif()

# Get the basename of the source path so the assertion is portable.
get_filename_component(src_name ${SRC} NAME)

# 1. The dump must contain at least one " ; <path>:<line>:<col>" comment
#    that mentions our source file. Trailing space + ` ; ` + the basename
#    is enough to skip incidental file-name mentions in non-loc contexts.
string(REGEX MATCHALL " ; [^\n]*${src_name}:[0-9]+:[0-9]+" loc_lines "${dump}")
list(LENGTH loc_lines n_locs)
if(n_locs LESS 1)
  message(FATAL_ERROR
    "expected at least one source loc annotation referencing ${src_name},\n"
    "but found none in:\n${dump}")
endif()

# 2. At least three distinct line numbers should appear, so a regression
#    that collapses every instruction's loc to the same line is caught.
set(distinct_lines "")
foreach(l IN LISTS loc_lines)
  string(REGEX MATCH "${src_name}:([0-9]+):" _ ${l})
  if(CMAKE_MATCH_1)
    list(APPEND distinct_lines ${CMAKE_MATCH_1})
  endif()
endforeach()
list(REMOVE_DUPLICATES distinct_lines)
list(LENGTH distinct_lines n_distinct)
if(n_distinct LESS 3)
  message(FATAL_ERROR
    "expected at least 3 distinct source line numbers in --dump-sir -v output,\n"
    "but only saw ${n_distinct}: ${distinct_lines}\n"
    "(this usually means SInstr.loc isn't being stamped from cur_loc_ in some\n"
    "emit chokepoint, so every instruction collapses to the same line)")
endif()
