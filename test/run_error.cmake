# Compile a Sail file with sailc and verify it FAILS in the expected way.
#
# Args (set with -D): SAILC, RT, SRC, OUT
#
# Reads the `// EXPECT-ERROR:` block at the bottom of SRC. Each line in
# the block is a substring that must appear in sailc's stderr, in order.
# The compile is required to exit non-zero — a clean compile is treated
# as a test failure even if the substrings happen to match nothing.
#
# The substring-in-order match is forgiving on column numbers, surrounding
# punctuation, and unrelated cascade errors, but pins down wording so a
# diagnostic regression doesn't slip through silently. Add as much or as
# little as you want to a test: a single substring on the message you
# care about is fine; multiple lines pin down ordering across errors.

include(${CMAKE_CURRENT_LIST_DIR}/extract_expect.cmake)
extract_expect_error(${SRC} EXPECTED)

# Pass --rt so a syntactically-valid input would actually link cleanly,
# rather than failing with "--rt is required" for a reason that has
# nothing to do with the diagnostic we're testing. The whole point of
# this runner is to detect when sailc *stops* failing on a test input.
execute_process(
  COMMAND ${SAILC} --rt ${RT} -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
  OUTPUT_VARIABLE stdout
  ERROR_VARIABLE stderr
)

if(rc EQUAL 0)
  message(FATAL_ERROR
    "sailc unexpectedly succeeded on ${SRC} (expected a compile error)\n"
    "----- stderr -----\n${stderr}\n----- stdout -----\n${stdout}")
endif()

# Walk through the expected substrings in order, advancing a cursor in
# stderr after each match. The first miss is reported with full context
# so the failure message is actually useful.
set(_cursor 0)
set(_idx 0)
foreach(_needle IN LISTS EXPECTED)
  math(EXPR _idx "${_idx} + 1")
  string(LENGTH "${stderr}" _stderr_len)
  string(SUBSTRING "${stderr}" ${_cursor} -1 _remaining)
  string(FIND "${_remaining}" "${_needle}" _hit)
  if(_hit EQUAL -1)
    message(FATAL_ERROR
      "expected stderr substring #${_idx} not found (after offset ${_cursor}):\n"
      "  needle:  '${_needle}'\n"
      "----- full stderr -----\n${stderr}\n----- end stderr -----")
  endif()
  string(LENGTH "${_needle}" _needle_len)
  math(EXPR _cursor "${_cursor} + ${_hit} + ${_needle_len}")
endforeach()
