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
    elseif(_line STREQUAL "// EXPECT:")
      set(_in_block TRUE)
    endif()
  endforeach()
  if(NOT _in_block)
    message(FATAL_ERROR "no `// EXPECT:` block found in ${src}")
  endif()
  set(${out_var} "${_collected}" PARENT_SCOPE)
endfunction()
