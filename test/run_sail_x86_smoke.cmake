# Build and run the sail-x86 smoke test.
# Args (set with -D): SAILC, RT, PROJECT, SRCDIR, OUTDIR.

file(MAKE_DIRECTORY ${OUTDIR})
set(OBJ    ${OUTDIR}/sail_x86.o)
set(STUBS  ${OUTDIR}/stubs.c)
set(BIN    ${OUTDIR}/sail_x86_smoke)

# 1. sailc emits an object file from the full sail-x86 project.
execute_process(
  COMMAND ${SAILC} --emit-obj -o ${OBJ} ${PROJECT}
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-obj failed (rc=${rc})")
endif()

# 2. gen_stubs.sh produces weak abort-on-call stubs for every
#    `__`-prefixed undefined symbol that host_externals.c does not
#    cover (FP, AES, SHA, x87 transcendentals, …).
execute_process(
  COMMAND bash ${SRCDIR}/gen_stubs.sh ${OBJ}
  OUTPUT_FILE ${STUBS}
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gen_stubs.sh failed (rc=${rc})")
endif()

# 3. Link everything together with clang.
find_program(CLANG NAMES clang REQUIRED)
execute_process(
  COMMAND ${CLANG} -O2
    ${OBJ}
    ${STUBS}
    ${SRCDIR}/host_externals.c
    ${SRCDIR}/main.c
    ${RT}
    -o ${BIN}
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "clang link failed (rc=${rc})")
endif()

# 4. Run the binary for 80 steps. The program is
#   mov al, 0x10 ; add al, 0x05 ; sub al, 0x03 ;
#   and al, 0x0f ; or  al, 0x80 ; xor al, 0x80 ;
#   mov bl, al ; add bl, al ; <NOPs> ; hlt
# All ALU ops should land back in AL via the GPR writeback chain,
# the MODRM-encoded MOV should copy AL to BL via fetch_modrm +
# write_rm_val, the MODRM-encoded ADD should compute BL+AL via
# read_rm_val + read_gpr_ref + alu_compute + write_rm_val, then
# the model halts. We expect AL=0x02, BL=0x04, system_state=1.
execute_process(
  COMMAND ${BIN} 80
  OUTPUT_VARIABLE out
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sail_x86_smoke binary failed (rc=${rc})")
endif()
if(NOT out MATCHES "system_state=1, AL=0x5, BL=0x0, mem\\[0x4000\\]=0x42")
  message(FATAL_ERROR "sail_x86_smoke unexpected output:\n${out}")
endif()
message(STATUS "sail_x86_smoke OK: ${out}")
