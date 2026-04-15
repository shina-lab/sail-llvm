# Compile struct_call.sail with upstream Sail, preserve the helper symbol
# the harness needs, and generate a tiny C harness against the upstream
# C backend ABI.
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
  COMMAND ${SAIL} -c --c-no-main --c-preserve default_sum
          -o ${OUTDIR}/model
          ${OUTDIR}/prepared.sail
  RESULT_VARIABLE rc
  ERROR_VARIABLE sail_stderr
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail -c failed:\n${sail_stderr}")
endif()

file(WRITE ${OUTDIR}/harness.c
"#include <stdio.h>\n"
"#include <stdlib.h>\n"
"#include \"model.h\"\n"
"\n"
"extern void model_init(void);\n"
"extern void model_fini(void);\n"
"\n"
"unit zmain(unit zarg) {\n"
"  (void) zarg;\n"
"  return UNIT;\n"
"}\n"
"\n"
"int main(void) {\n"
"  model_init();\n"
"  sail_int sum;\n"
"  CREATE(sail_int)(&sum);\n"
"  zdefault_sum(&sum, UNIT);\n"
"  long long got = (long long) mpz_get_si(sum);\n"
"  KILL(sail_int)(&sum);\n"
"  model_fini();\n"
"  if (got != 147) {\n"
"    printf(\"FAIL: default_sum() = %lld (expected 147)\\n\", got);\n"
"    return 1;\n"
"  }\n"
"  printf(\"default_sum=%lld\\n\", got);\n"
"  return 0;\n"
"}\n")

execute_process(
  COMMAND clang -O0
          -Wno-implicit-function-declaration
          -I${SAIL_LIB}
          -I${OUTDIR}
          ${OUTDIR}/model.c
          ${OUTDIR}/harness.c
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
  message(FATAL_ERROR "official Sail struct_call link failed:\n${clang_stderr}")
endif()

execute_process(
  COMMAND ${OUTDIR}/test_bin
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail struct_call execution failed (rc=${rc})")
endif()
