#ifndef SAIL_RT_PUBLIC_SAIL_H
#define SAIL_RT_PUBLIC_SAIL_H

// Minimal sail.h shim — the GMP-free replacement for OCaml Sail's
// upstream `sail2/lib/sail.h`. Phase 4 grows this into the full
// surface (lbits storage, CREATE/KILL/COPY/EQUAL macros, mpz_get_si
// shims) that hand-written extern code expects. Phase 3 only needs
// enough to compile the generated header and wrappers for the
// e2e test corpus, so we provide the bare scalar typedefs.

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

// `unit` is OCaml Sail's `int`-typedef carrying value 0. We match
// it so the generated wrapper's return statements
// (`return __sail_zmain(...)`) compile when the SIR-side return
// type is Unit.
typedef int unit;
#define UNIT 0

// `sail_string` is a plain C string. Hand-written extern code
// stores them as `const char *` with malloc/free lifetime.
typedef const char *sail_string;

// `fbits` (≤ 64-bit) bitvector — sailc emits these as the
// closest-fitting unsigned int type, but the OCaml Sail name is
// preserved for source compatibility.
typedef uint64_t fbits;

// `sail_int` — OCaml Sail's arbitrary-precision integer type, in
// our binding capped to 64 bits via the 1-element-array typedef
// trick. This preserves the existing calling convention so hand-
// written extern code that takes `sail_int n` and calls
// `mpz_get_si(n)` keeps compiling without source changes. Models
// that pass an integer wider than 64 bits across the C++ boundary
// will silently truncate — that's the documented limitation of the
// GMP-free binding.
typedef int64_t sail_int[1];

#ifdef __cplusplus
} // extern "C"
#endif

#endif
