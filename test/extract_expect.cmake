# extract_expect(<src> <out_var>)
#
# Read the `// EXPECT:` block at the end of a Sail test source file and
# return the expected output as a newline-joined string in <out_var>.
#
# Format in the source file:
#
#   // EXPECT:
#   // line one
#   // line two
#
# The marker line must be exactly `// EXPECT:`. Subsequent lines that begin
# with `//` are collected as expected output, with the leading `// ` (or
# `//`) stripped. Collection stops at the first non-comment line or EOF.

function(extract_expect src out_var)
  _extract_marker_block("${src}" "// EXPECT:" _collected _found)
  if(NOT _found)
    message(FATAL_ERROR "no `// EXPECT:` block found in ${src}")
  endif()
  set(${out_var} "${_collected}" PARENT_SCOPE)
endfunction()

# extract_expect_error(<src> <out_list_var>)
#
# Read the `// EXPECT-ERROR:` block at the end of a Sail test source file
# and return the expected stderr substrings as a CMake list in
# <out_list_var>. Each line is one substring; the runner checks that they
# appear in order in the compiler's stderr.
#
# Format in the source file:
#
#   // EXPECT-ERROR:
#   // foo.sail:2:10: error: expected function name
#   // expected top-level declaration
#
# The marker line must be exactly `// EXPECT-ERROR:`. Subsequent `//`-
# prefixed lines are collected and the leading `// ` is stripped.
function(extract_expect_error src out_list_var)
  _extract_marker_block("${src}" "// EXPECT-ERROR:" _collected _found)
  if(NOT _found)
    message(FATAL_ERROR "no `// EXPECT-ERROR:` block found in ${src}")
  endif()
  # Split joined string back into a list on \n. file(STRINGS) above used
  # \n as the join separator, so this round-trips cleanly.
  string(REPLACE "\n" ";" _as_list "${_collected}")
  if("${_as_list}" STREQUAL "")
    message(FATAL_ERROR "`// EXPECT-ERROR:` block in ${src} is empty")
  endif()
  set(${out_list_var} "${_as_list}" PARENT_SCOPE)
endfunction()

# Internal helper. Walks <src> looking for an exact-match marker line, then
# collects subsequent `//`-prefixed lines (with one optional leading space
# stripped) joined by \n into <out_var>. Sets <found_var> to TRUE iff the
# marker was seen at all (even if the block has zero body lines).
function(_extract_marker_block src marker out_var found_var)
  file(STRINGS "${src}" _lines)
  set(_in_block FALSE)
  set(_collected "")
  set(_first TRUE)
  foreach(_line IN LISTS _lines)
    if(_in_block)
      if(_line MATCHES "^//[ ]?(.*)$")
        if(_first)
          set(_collected "${CMAKE_MATCH_1}")
          set(_first FALSE)
        else()
          set(_collected "${_collected}\n${CMAKE_MATCH_1}")
        endif()
      else()
        break()
      endif()
    elseif(_line STREQUAL "${marker}")
      set(_in_block TRUE)
    endif()
  endforeach()
  set(${out_var} "${_collected}" PARENT_SCOPE)
  set(${found_var} ${_in_block} PARENT_SCOPE)
endfunction()
