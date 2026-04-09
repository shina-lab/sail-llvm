# Build and run the sail-x86 PM-entry smoke test. Reuses the
# already-built sail_x86.o + stubs.c that the realmode smoke test
# produces (TEST_DEPENDS in CMakeLists.txt orders this after the
# realmode test) and links them with main_pm32.c.
# Args (set with -D): RT, SRCDIR, OUTDIR.

set(OBJ    ${OUTDIR}/sail_x86.o)
set(STUBS  ${OUTDIR}/stubs.c)
set(BIN    ${OUTDIR}/sail_x86_pm32)

if(NOT EXISTS ${OBJ})
  message(FATAL_ERROR "${OBJ} not built — realmode smoke test must run first")
endif()

find_program(CLANG NAMES clang REQUIRED)
execute_process(
  COMMAND ${CLANG} -O2
    ${OBJ}
    ${STUBS}
    ${SRCDIR}/host_externals.c
    ${SRCDIR}/main_pm32.c
    ${RT}
    -o ${BIN}
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "clang link failed (rc=${rc})")
endif()

execute_process(
  COMMAND ${BIN}
  OUTPUT_VARIABLE out
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sail_x86_pm32 binary failed (rc=${rc})\n${out}")
endif()
# Expected: 32-bit PM entered (mode=1), mov ebx, 0x12345678 ran, HLT.
if(NOT out MATCHES "mode=1 EBX=0x12345678 system_state=1")
  message(FATAL_ERROR "sail_x86_pm32 unexpected output:\n${out}")
endif()
message(STATUS "sail_x86_pm32 OK: ${out}")
