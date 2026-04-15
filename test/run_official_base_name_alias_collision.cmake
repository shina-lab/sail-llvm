# Compile base_name_alias_collision.sail with upstream Sail's C++ backend
# and run a tiny bespoke harness against the upstream lbits-based API.
# Args: SAIL, SAIL_LIB, SRC, OUTDIR

file(MAKE_DIRECTORY ${OUTDIR})

execute_process(
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/prepare_official_sail.py
          ${SRC} ${OUTDIR}/prepared.sail
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail source preparation failed")
endif()

execute_process(
  COMMAND ${SAIL} --cpp
          --c-no-main
          --c-preserve choose
          --cpp-class-name Model
          --cpp-namespace model
          -o ${OUTDIR}/base_name_alias_collision
          ${OUTDIR}/prepared.sail
  RESULT_VARIABLE rc
  ERROR_VARIABLE sail_stderr
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail --cpp failed:\n${sail_stderr}")
endif()

file(WRITE ${OUTDIR}/harness.cpp
"#include <cstdio>\n"
"#include \"base_name_alias_collision.h\"\n"
"\n"
"int main() {\n"
"  model::Model m;\n"
"  lbits in;\n"
"  CREATE(lbits)(&in);\n"
"  CONVERT_OF(lbits, fbits)(&in, UINT64_C(0x1234), UINT64_C(64), true);\n"
"  lbits out;\n"
"  CREATE(lbits)(&out);\n"
"  m.zchoose(&out, in);\n"
"  uint64_t v = CREATE_OF(fbits, lbits)(out, true);\n"
"  KILL(lbits)(&out);\n"
"  KILL(lbits)(&in);\n"
"  if (v != UINT64_C(0x1234)) {\n"
"    std::printf(\"bad=0x%llx\\n\", (unsigned long long)v);\n"
"    return 1;\n"
"  }\n"
"  std::printf(\"ok\\n\");\n"
"  return 0;\n"
"}\n")

execute_process(
  COMMAND clang++ -std=c++23 -O0
          -I${SAIL_LIB}
          -I${OUTDIR}
          ${OUTDIR}/base_name_alias_collision.cpp
          ${OUTDIR}/harness.cpp
          ${SAIL_LIB}/sail.c
          ${SAIL_LIB}/rts.c
          ${SAIL_LIB}/sail_failure.c
          ${SAIL_LIB}/elf.c
          ${SAIL_LIB}/cJSON.c
          -lgmp
          -lz
          -o ${OUTDIR}/test_bin
  RESULT_VARIABLE rc
  ERROR_VARIABLE clang_stderr
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail base_name_alias_collision link failed:\n${clang_stderr}")
endif()

execute_process(
  COMMAND ${OUTDIR}/test_bin
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail base_name_alias_collision execution failed (rc=${rc})")
endif()
