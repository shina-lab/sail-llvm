# Compile may_throw_alias.sail with upstream Sail's C++ backend and run a
# small bespoke harness that checks the translated value and exception flag.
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
          --c-preserve translate
          --cpp-class-name Model
          --cpp-namespace model
          -o ${OUTDIR}/may_throw_alias
          ${OUTDIR}/prepared.sail
  RESULT_VARIABLE rc
  ERROR_VARIABLE sail_stderr
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail --cpp failed:\n${sail_stderr}")
endif()

file(WRITE ${OUTDIR}/harness.cpp
"#include <cstdio>\n"
"#include \"may_throw_alias.h\"\n"
"\n"
"int main() {\n"
"  model::Model m;\n"
"  m.model_init();\n"
"  auto ok = m.ztranslate(0);\n"
"  if (ok != 0x1234ull) {\n"
"    std::printf(\"FAIL: ztranslate(0)=0x%llx\\n\", (unsigned long long) ok);\n"
"    return 1;\n"
"  }\n"
"  if (m.have_exception) {\n"
"    std::printf(\"FAIL: unexpected exception on success path\\n\");\n"
"    return 1;\n"
"  }\n"
"  m.have_exception = false;\n"
"  (void) m.ztranslate(1);\n"
"  if (!m.have_exception) {\n"
"    std::printf(\"FAIL: missing exception after throw\\n\");\n"
"    return 1;\n"
"  }\n"
"  m.have_exception = false;\n"
"  std::printf(\"ok=0x%llx\\n\", (unsigned long long) ok);\n"
"  std::printf(\"throw_seen=%d\\n\", (int) m.have_exception);\n"
"  m.model_fini();\n"
"  return 0;\n"
"}\n")

execute_process(
  COMMAND clang++ -std=c++23 -O0
          -I${SAIL_LIB}
          -I${OUTDIR}
          ${OUTDIR}/may_throw_alias.cpp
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
  message(FATAL_ERROR "official Sail may_throw_alias link failed:\n${clang_stderr}")
endif()

execute_process(
  COMMAND ${OUTDIR}/test_bin
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail may_throw_alias execution failed (rc=${rc})")
endif()
