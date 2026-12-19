#ifndef SAIL_RT_PUBLIC_SAIL_H
#define SAIL_RT_PUBLIC_SAIL_H

// GMP-free replacement for OCaml Sail's upstream `sail2/lib/sail.h`.
//
// The upstream header carries `sail_int` as a GMP `mpz_t` and
// `lbits` as `{ mp_bitcnt_t len; mpz_t *bits; }`. Hand-written
// extern code in sail-x86 (and the other emulators we want to host)
// uses both: it takes `sail_int` parameters, calls
// `mpz_get_si(n)` to extract a 64-bit integer, returns lbits via
// out-pointers, etc. To make those translation units compile and
// link without dragging in GMP we provide:
//
//  * `sail_int` as a 1-element `__int128` array typedef. The
//    1-element-array trick is what GMP uses for `mpz_t`, so the
//    same calling convention works: a function declared
//    `void f(sail_int n)` takes a single pointer-decayed argument
//    that hand-written `mpz_get_si(n)` can dereference.
//  * `lbits` as a fixed-capacity inline buffer. 128 bytes (1024
//    bits) is enough for every sail-x86 use we've inventoried
//    (x87 80-bit, AES/XMM 128-bit, AVX-512 ZMM 512-bit, plus
//    headroom for the page-cross 64-byte memory accesses).
//  * Function-shaped macros (`CREATE`, `KILL`, `COPY`, `EQUAL`,
//    `CONVERT_OF`, `CREATE_OF`, `RECREATE_OF`, `UNDEFINED`) that
//    expand to the corresponding `<verb>_<type>` symbol — same
//    name layout as upstream, so hand-written extern code that
//    spells `CREATE(lbits)(&v)` keeps compiling.
//  * Inline implementations of the most common 64-bit-fast-path
//    operations (slice/append/CONVERT_OF for the ≤64-bit case
//    that the bits_to_bytes / bytes_to_bits helpers walk).
//    Anything wider falls through to a placeholder that aborts at
//    runtime — Phase 5 fills these in as the differential test
//    against the OCaml-Sail-built sail-x86 demands them.
//
// `sail_int` is 128 bits wide, matching the compiler's internal
// representation of Sail's mathematical integer type.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef __cplusplus
extern "C" {
#endif

// ----------------------------------------------------------------
// Scalar types
// ----------------------------------------------------------------

// `unit` is OCaml Sail's `int`-typedef carrying value 0. It's the
// return type of every Sail function whose source returns Unit;
// the C++ extern code stores 0 into it explicitly.
typedef int unit;
#define UNIT 0

// `mach_int` is OCaml Sail's machine integer (64-bit). Used as the
// return type of CONVERT_OF(mach_int, sail_int) and similar.
typedef int64_t mach_int;

// `mach_bits` is OCaml Sail's 64-bit fixed-width bitvector alias.
// Hand-written extern code uses both `fbits` and `mach_bits` for
// the same shape; provide the alias so upstream extern signatures
// like `unit plat_term_write(mach_bits)` compile against sailc's
// runtime header.
typedef uint64_t mach_bits;

// `sail_string` is a plain C string. Hand-written extern code
// stores them as `const char *` with malloc/free lifetime.
typedef const char *sail_string;
typedef const char *const_sail_string;

// `fbits` (≤ 64-bit) bitvector value, stored as a plain
// uint64_t. The OCaml Sail name is preserved for source
// compatibility.
typedef uint64_t fbits;

// `sbits` (≤ 64-bit) bitvector with an explicit length field.
typedef struct {
  uint64_t bits;
  uint64_t len;
} sbits;

// `sail_int` — OCaml Sail's arbitrary-precision integer, in our
// binding represented as 128-bit. The 1-element-array typedef
// preserves the GMP `mpz_t` calling convention so existing extern
// code that takes `sail_int n` and calls `mpz_get_si(n)` keeps
// compiling without source changes.
typedef __int128 sail_int[1];

// `lbits` — variable-width bitvector. Upstream stores the bits
// behind a `mpz_t *`; we use an inline fixed-capacity buffer so
// extern code can pass and return lbits values by value without
// touching the heap. The buffer is sized for the widest sail-x86
// use case: AVX-512 ZMM (512 bits) plus headroom.
#define SAIL_LBITS_MAX_BITS 1024
#define SAIL_LBITS_MAX_WORDS (SAIL_LBITS_MAX_BITS / 64)
typedef struct {
  uint64_t len; // number of meaningful bits, 0..SAIL_LBITS_MAX_BITS
  uint64_t bits[SAIL_LBITS_MAX_WORDS];
} lbits;

// ----------------------------------------------------------------
// CREATE / KILL / COPY / EQUAL / CONVERT_OF macro family
// ----------------------------------------------------------------
//
// Mirrors upstream sail2/lib/sail.h's symbol-name conventions.
// Hand-written extern code spells these as e.g.
// `CREATE(lbits)(&v)` and `CONVERT_OF(fbits, lbits)(val, true)`,
// and the macro expansion picks the matching `<verb>_<type>`
// inline below.

#define CREATE(type) create_##type
#define KILL(type) kill_##type
#define RECREATE(type) recreate_##type
#define COPY(type) copy_##type
#define EQUAL(type) eq_##type
#define UNDEFINED(type) undefined_##type
#define CONVERT_OF(t1, t2) convert_##t1##_of_##t2
#define CREATE_OF(t1, t2) create_##t1##_of_##t2
#define RECREATE_OF(t1, t2) recreate_##t1##_of_##t2

// Helper: compute a bitmask of `width` low bits. Returns all-ones for width
// >= 64.
static inline uint64_t bitmask(uint64_t width) {
  return width >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << width) - 1;
}

// ---- unit ------------------------------------------------------
static inline bool eq_unit(const unit a, const unit b) {
  (void)a;
  (void)b;
  return true;
}

// ---- mach_int --------------------------------------------------
static inline bool eq_mach_int(const mach_int a, const mach_int b) {
  return a == b;
}

// ---- bool ------------------------------------------------------
static inline bool eq_bool(const bool a, const bool b) { return a == b; }

// ---- fbits -----------------------------------------------------
static inline bool eq_fbits(const fbits a, const fbits b) { return a == b; }

// ---- sail_string -----------------------------------------------
static inline bool eq_sail_string(const_sail_string a, const_sail_string b) {
  if (a == b)
    return true;
  if (!a || !b)
    return false;
  return strcmp(a, b) == 0;
}

// ---- sail_int --------------------------------------------------
//
// sail_int is `__int128[1]`, so a function-style "create" /
// "kill" is a no-op — the storage lives on the caller's stack.
// COPY assigns the underlying value; CONVERT_OF truncates to
// mach_int (64-bit) for backward compatibility.
static inline void create_sail_int(sail_int *p) { (*p)[0] = 0; }
static inline void kill_sail_int(sail_int *p) { (void)p; }
static inline void copy_sail_int(sail_int *dst, const sail_int src) {
  (*dst)[0] = src[0];
}
static inline bool eq_sail_int(const sail_int a, const sail_int b) {
  return a[0] == b[0];
}
static inline void create_sail_int_of_mach_int(sail_int *p, const mach_int v) {
  (*p)[0] = v;
}
static inline void recreate_sail_int_of_mach_int(sail_int *p,
                                                 const mach_int v) {
  (*p)[0] = v;
}
static inline void convert_sail_int_of_mach_int(sail_int *p, const mach_int v) {
  (*p)[0] = v;
}
static inline mach_int convert_mach_int_of_sail_int(const sail_int v) {
  return v[0];
}

// `mpz_get_si` and `mpz_set_si` are the two GMP entry points
// hand-written extern code reaches for. With sail_int as
// int64_t[1], `mpz_get_si(n)` is just `n[0]` and `mpz_set_si(p, v)`
// is `p[0] = v`. We provide them as macros so they look like the
// GMP function-call expressions in source.
#define mpz_get_si(n) ((n)[0])
#define mpz_set_si(p, v) ((void)((p)[0] = (v)))

// ---- lbits -----------------------------------------------------
//
// CREATE/KILL/COPY zero or memcpy the inline buffer; the upstream
// API expects the type to be reusable across multiple writes
// inside one extern function, so we initialise to len=0.
static inline void create_lbits(lbits *p) {
  p->len = 0;
  memset(p->bits, 0, sizeof p->bits);
}
static inline void kill_lbits(lbits *p) { (void)p; }
static inline void copy_lbits(lbits *dst, const lbits src) { *dst = src; }
static inline bool eq_lbits(const lbits a, const lbits b) {
  if (a.len != b.len)
    return false;
  uint64_t words = (a.len + 63) / 64;
  return memcmp(a.bits, b.bits, words * sizeof(uint64_t)) == 0;
}

// CONVERT_OF(fbits, lbits): extract the low 64 bits.
static inline fbits convert_fbits_of_lbits(const lbits v, const bool _ord) {
  (void)_ord;
  return v.len == 0 ? 0 : v.bits[0];
}
static inline fbits convert_fbits_of_sbits(const sbits v, const bool _ord) {
  (void)_ord;
  return v.bits;
}

// CONVERT_OF(lbits, fbits): pack a single fbits chunk into the
// inline buffer. Width must fit in SAIL_LBITS_MAX_BITS.
static inline void convert_lbits_of_fbits(lbits *out, const fbits v,
                                          const uint64_t width,
                                          const bool _ord) {
  (void)_ord;
  out->len = width;
  memset(out->bits, 0, sizeof out->bits);
  out->bits[0] = v & bitmask(width);
}
static inline void convert_lbits_of_sbits(lbits *out, const sbits v,
                                          const bool _ord) {
  convert_lbits_of_fbits(out, v.bits, v.len, _ord);
}

// CREATE_OF(lbits, fbits) is the create-and-convert combo. We
// keep the same signature even though create is a no-op for the
// inline-buffer lbits.
static inline void create_lbits_of_fbits(lbits *p, const fbits v,
                                         const uint64_t width,
                                         const bool _ord) {
  create_lbits(p);
  convert_lbits_of_fbits(p, v, width, _ord);
}
static inline void recreate_lbits_of_fbits(lbits *p, const fbits v,
                                           const uint64_t width,
                                           const bool _ord) {
  convert_lbits_of_fbits(p, v, width, _ord);
}
static inline void create_lbits_of_sbits(lbits *p, const sbits v,
                                         const bool _ord) {
  create_lbits(p);
  convert_lbits_of_sbits(p, v, _ord);
}
static inline void recreate_lbits_of_sbits(lbits *p, const sbits v,
                                           const bool _ord) {
  convert_lbits_of_sbits(p, v, _ord);
}

// ----------------------------------------------------------------
// Bitvector helpers (slice / append / extract)
// ----------------------------------------------------------------
//
// Phase 4 implements the ≤64-bit fast paths that bits_to_bytes /
// bytes_to_bits walk; wider widths abort at runtime with a clear
// message so a regression is loud rather than silently truncating.
// Phase 5 grows these as the differential test against the
// OCaml-Sail-built sail-x86 demands wider lbits.

static inline void __sail_runtime_abort(const char *what) {
  std::fprintf(stderr, "sail.h: %s not yet implemented for >64-bit lbits\n",
               what);
  std::abort();
}

static inline void slice(lbits *out, const lbits src, const sail_int start,
                         const sail_int len) {
  uint64_t s = (uint64_t)start[0];
  uint64_t l = (uint64_t)len[0];
  out->len = l;
  memset(out->bits, 0, sizeof out->bits);
  if (l == 0 || src.len == 0 || s >= src.len)
    return;
  // Extract l bits starting at bit position s from src.bits[].
  // src.bits[] is in little-endian 64-bit word order.
  uint64_t out_words = (l + 63) / 64;
  for (uint64_t i = 0; i < out_words; i++) {
    uint64_t bit_pos = s + i * 64;
    uint64_t word_idx = bit_pos / 64;
    uint64_t bit_off = bit_pos % 64;
    if (word_idx >= 16) break;
    uint64_t v = src.bits[word_idx] >> bit_off;
    if (bit_off != 0 && word_idx + 1 < 16)
      v |= src.bits[word_idx + 1] << (64 - bit_off);
    out->bits[i] = v;
  }
  // Mask off excess bits in the top word.
  uint64_t top_bits = l % 64;
  if (top_bits != 0 && out_words > 0)
    out->bits[out_words - 1] &= bitmask(top_bits);
}

static inline void append(lbits *out, const lbits hi, const lbits lo) {
  uint64_t total = hi.len + lo.len;
  out->len = total;
  memset(out->bits, 0, sizeof out->bits);
  // Copy lo into the low bits
  uint64_t lo_words = (lo.len + 63) / 64;
  for (uint64_t i = 0; i < lo_words && i < SAIL_LBITS_MAX_WORDS; i++)
    out->bits[i] = lo.bits[i];
  // Mask the topmost lo word
  if (lo.len > 0 && lo.len % 64 != 0) {
    uint64_t top_idx = (lo.len - 1) / 64;
    out->bits[top_idx] &= bitmask(lo.len % 64);
  }
  // Shift hi left by lo.len bits and OR into out
  uint64_t hi_words = (hi.len + 63) / 64;
  uint64_t word_off = lo.len / 64;
  uint64_t bit_off = lo.len % 64;
  for (uint64_t i = 0; i < hi_words && word_off + i < SAIL_LBITS_MAX_WORDS; i++) {
    if (bit_off == 0) {
      out->bits[word_off + i] |= hi.bits[i];
    } else {
      out->bits[word_off + i] |= hi.bits[i] << bit_off;
      if (word_off + i + 1 < SAIL_LBITS_MAX_WORDS)
        out->bits[word_off + i + 1] |= hi.bits[i] >> (64 - bit_off);
    }
  }
}

#ifdef __cplusplus
} // extern "C"

// ----------------------------------------------------------------
// sail_bits_field<N>: layout-compatible wrapper for _BitInt(N)
// that provides an lbits-compatible interface for hand-written
// extern code. sizeof == sizeof(_BitInt(N)); the .o's GEP
// offsets stay correct. Hand-written code that does:
//   bits_to_bytes(m.zx87_ST.data[i], buf, 10)
//   bytes_to_bits(&m.zx87_ST.data[i], buf, 10, 80)
//   RECREATE(lbits)(&m.zx87_ST.data[i])
// compiles because of the implicit lbits conversion operator
// and the template overloads below.
// ----------------------------------------------------------------

#define SAIL_BITS_FIELD_DEFINED 1

// LLVM aligns _BitInt / iN with N > 64 to 16 bytes on x86-64 and
// rounds the alloc size up to the alignment boundary. The natural
// `uint64_t __value[ceil(N/64)]` has alignment 8 and size
// ceil(N/64)*8, which differs from LLVM's alloc size whenever the
// latter isn't a multiple of 16 (e.g. bits(192) → C++ 24 vs LLVM
// 32). That shows up as ModelState offset drift under --cpp. For
// N > 64 force alignas(16) so sizeof matches getTypeAllocSize; for
// N <= 64 keep the natural uint64_t alignment (8), since alignas
// below the type's minimum alignment is a compile error and narrow
// bits(N) field values never reach sail_bits_field in ModelState
// (cpp_type_for returns uint8_t / uint16_t / ... for N <= 64).
template <int N>
struct alignas((N) > 64 ? 16 : alignof(uint64_t)) sail_bits_field {
  uint64_t __value[(N + 63) / 64] = {};

  // lbits-compatible read-only members.
  static constexpr uint64_t len = N;

  sail_bits_field() = default;
  sail_bits_field(const lbits &src) { *this = src; }

  // Implicit conversion to lbits (by-value pass to helpers).
  operator lbits() const {
    lbits r = {};
    r.len = N;
    static_assert(sizeof(__value) <= sizeof(r.bits));
    std::memcpy(r.bits, &__value, sizeof(__value));
    return r;
  }

  // Assignment from lbits (results of bytes_to_bits etc.).
  sail_bits_field &operator=(const lbits &lb) {
    static_assert(sizeof(__value) <= sizeof(lb.bits));
    std::memset(__value, 0, sizeof(__value));
    std::memcpy(&__value, lb.bits, sizeof(__value));
    return *this;
  }
};

// Template overloads so bits_to_bytes / bytes_to_bits /
// CREATE / KILL / RECREATE / COPY work on sail_bits_field<N>*
// the same way they work on lbits*.

// Self-contained template overloads of bits_to_bytes /
// bytes_to_bits for sail_bits_field<N>. These use direct memcpy
// instead of delegating to the lbits-typed originals (which live
// in target-specific headers like x86-helpers.h, not in sail.h).
// When both overloads are in scope (x86-helpers.h includes sail.h,
// and the template is declared here), C++ overload resolution
// picks the template for sail_bits_field<N> args and the original
// for lbits args — no shadowing.

template <int N>
static inline void bits_to_bytes(sail_bits_field<N> val, uint8_t *out,
                                 size_t nbytes) {
  std::memcpy(out, &val.__value, nbytes);
}

template <int N>
static inline void bytes_to_bits(sail_bits_field<N> *out, const uint8_t *in,
                                 size_t nbytes, size_t nbits) {
  (void)nbytes;
  (void)nbits;
  std::memset(out->__value, 0, sizeof(out->__value));
  std::memcpy(&out->__value, in, (nbits + 7) / 8);
}

template <int N> static inline void create_lbits(sail_bits_field<N> *p) {
  std::memset(p->__value, 0, sizeof(p->__value));
}
template <int N> static inline void kill_lbits(sail_bits_field<N> *) {}
template <int N> static inline void recreate_lbits(sail_bits_field<N> *p) {
  std::memset(p->__value, 0, sizeof(p->__value));
}
template <int N>
static inline void copy_lbits(sail_bits_field<N> *dst, const lbits &src) {
  *dst = src;
}
// Direct stores into sail_bits_field<N>. These are NOT overloads
// of the lbits functions above — they have completely different
// semantics (no len field, direct _BitInt store). Named explicitly
// to avoid the accidental-overload confusion that previously caused
// the reverse trampoline to read from the wrong buffer offset.
template <int N>
static inline void store_fbits_into(sail_bits_field<N> *out, fbits v) {
  std::memset(out->__value, 0, sizeof(out->__value));
  std::memcpy(out->__value, &v, sizeof(v));
}

// Backwards-compatibility shims: hand-written OCaml Sail externs
// call CREATE_OF(lbits, fbits)(&field, val, width, ord) where
// &field may be a sail_bits_field<N>*. These forward to the
// correctly-named function above.
template <int N>
static inline void convert_lbits_of_fbits(sail_bits_field<N> *out, fbits v,
                                          uint64_t, bool) {
  store_fbits_into(out, v);
}
template <int N>
static inline void create_lbits_of_fbits(sail_bits_field<N> *p, fbits v,
                                         uint64_t, bool) {
  store_fbits_into(p, v);
}
template <int N>
static inline void recreate_lbits_of_fbits(sail_bits_field<N> *p, fbits v,
                                           uint64_t, bool) {
  store_fbits_into(p, v);
}

#else
// C mode — no templates.
#endif

#endif
