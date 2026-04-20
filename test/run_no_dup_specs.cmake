# Regression test for the seed-vs-call-site mangling mismatch in
# SpecializationCache::enqueue_from_signature. The cache used to seed
# the default spec for a monomorphic-root function under the function's
# bare name (e.g. "crc32") while every call site mangled the same spec
# under "<name>$<param-mangle>" (e.g. "crc32$i64_i64_i64_i64"). The two
# would never dedupe through `add()`'s full_key, so the SIR ended up
# with two definitions of the same function — one under each name —
# both fully lowered into the LLVM module.
#
# This test compiles crc.sail with --emit-ll and asserts that:
#   1. The mangled spec is present (the form actually called from
#      zmain). Symbol names are z-encoded.
#   2. Any bare-name definition is only a thin forwarding wrapper,
#      not a second full implementation seeded under the wrong key.
#
# Args (set with -D): SAILC, RT, SRC, OUT

execute_process(
  COMMAND ${SAILC} --emit-ll --rt ${RT} -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --emit-ll failed (rc=${rc})")
endif()

file(READ ${OUT} ll)

# The mangled specs are what zmain actually calls — they must exist.
# z-encoded: crc32$B32_B32_B32_B32 → zcrc32z4B32_B32_B32_B32
if(NOT ll MATCHES "define[^\n]* @zcrc32z4B32_B32_B32_B32")
  message(FATAL_ERROR
    "expected `define ... @zcrc32z4B32_B32_B32_B32` in the IR\n"
    "(the z-encoded spec for the four-bits(32)-arg call from zmain)")
endif()
if(NOT ll MATCHES "define[^\n]* @zcrc_stepz4B32_B32")
  message(FATAL_ERROR
    "expected `define ... @zcrc_stepz4B32_B32` in the IR")
endif()

# Bare exported aliases are now intentional, but they must remain
# one-block forwarding wrappers into the mangled implementation.
if(ll MATCHES "define[^\n]* @zcrc32\\(" AND
   NOT ll MATCHES "define[^\n]* @zcrc32\\([^}]*call [^\n]*@zcrc32z4B32_B32_B32_B32")
  message(FATAL_ERROR
    "found a bare `define ... @zcrc32(` that is not a forwarding\n"
    "wrapper into `@zcrc32z4B32_B32_B32_B32`.")
endif()
if(ll MATCHES "define[^\n]* @zcrc_step\\(" AND
   NOT ll MATCHES "define[^\n]* @zcrc_step\\([^}]*call [^\n]*@zcrc_stepz4B32_B32")
  message(FATAL_ERROR
    "found a bare `define ... @zcrc_step(` that is not a forwarding\n"
    "wrapper into `@zcrc_stepz4B32_B32`.")
endif()
