# Compile-only smoke test for the GMP-free sail.h shim. Asserts:
#   - the header parses cleanly under C++23 from a translation unit
#     that mirrors the surface sail-x86's emu-shared/x86-helpers.h
#     reaches for (CREATE/KILL/CONVERT_OF/COPY/slice/append, plus
#     mpz_get_si on a sail_int taken by reference)
#   - the resulting object file does NOT define or reference any
#     `mpz_*` symbol — that's the no-GMP invariant the wrapper
#     deliverable depends on.
#
# Args (set with -D): RT_INCLUDE, OUTDIR.

file(MAKE_DIRECTORY ${OUTDIR})

file(WRITE ${OUTDIR}/sail_h_probe.cpp "
#include \"sail.h\"

// Mirror the patterns sail-x86's emu-shared/x86-helpers.h uses, so
// any drift in the macro / function surface fails this test before
// it shows up as a sail-x86 build break.
extern \"C\" int probe(sail_int n) {
  // mpz_get_si — must be a no-op cast over the 1-element-array.
  long long v = mpz_get_si(n);

  sail_int start, len;
  CREATE(sail_int)(&start);
  CREATE(sail_int)(&len);
  CONVERT_OF(sail_int, mach_int)(&start, 0);
  CONVERT_OF(sail_int, mach_int)(&len, 32);

  lbits chunk, acc, tmp;
  CREATE(lbits)(&chunk);
  CREATE(lbits)(&acc);
  CREATE(lbits)(&tmp);
  CONVERT_OF(lbits, fbits)(&acc, (fbits)0xdeadbeef, 32, true);

  fbits f = CONVERT_OF(fbits, lbits)(acc, true);
  (void)f;

  slice(&chunk, acc, start, len);
  append(&tmp, acc, chunk);
  COPY(lbits)(&acc, tmp);

  KILL(lbits)(&tmp);
  KILL(lbits)(&acc);
  KILL(lbits)(&chunk);
  KILL(sail_int)(&len);
  KILL(sail_int)(&start);

  return (int)v;
}
")

execute_process(
  COMMAND clang++ -std=c++23 -c
                  -I${RT_INCLUDE}
                  ${OUTDIR}/sail_h_probe.cpp
                  -o ${OUTDIR}/sail_h_probe.o
  RESULT_VARIABLE _rc
  ERROR_VARIABLE _err
)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "sail.h compile failed (rc=${_rc}):\n${_err}")
endif()

execute_process(
  COMMAND nm ${OUTDIR}/sail_h_probe.o
  OUTPUT_VARIABLE _nm
)
if(_nm MATCHES "mpz_")
  message(FATAL_ERROR "sail.h leaked an mpz_* symbol into the probe object:\n${_nm}")
endif()
