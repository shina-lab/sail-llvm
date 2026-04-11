#include "sail_rt.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Heap-allocate a printf-formatted string. The result is owned by the
 * caller; Sail's runtime currently leaks these (lifetime tied to program
 * end), matching the existing sail_dec_str / sail_string_of_bits /
 * sail_hex_str behaviour. */
static const char *vsail_strdup_format(const char *fmt, ...) {
  char buf[64];
  va_list ap;
  va_start(ap, fmt);
  int len = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (len < 0) len = 0;
  char *out = (char *)malloc((size_t)len + 1);
  memcpy(out, buf, (size_t)len + 1);
  return out;
}

const char *sail_dec_str(long long n) {
  return vsail_strdup_format("%lld", n);
}

const char *sail_string_of_bits(unsigned long long val, int width) {
  /* Match sail_print_bits format: 0xNN with width-padded hex digits. */
  int hex_digits = (width + 3) / 4;
  return vsail_strdup_format("0x%0*llX", hex_digits, val);
}

const char *sail_hex_str(long long n) {
  /* Sail's hex_str prints "0x" prefix and lowercase hex with no padding. */
  if (n < 0)
    return vsail_strdup_format("-0x%llx", -n);
  return vsail_strdup_format("0x%llx", n);
}

int sail_string_eq(const char *a, const char *b) {
  if (a == b) return 1;
  if (!a || !b) return 0;
  return strcmp(a, b) == 0;
}

/* Sail prelude `string_length`. Bare-named so the SIR Call lowering's
 * fall-through path resolves it at link time without needing an entry
 * in sir_build's per-name dispatch block. Returns the number of bytes
 * (not codepoints), which matches the upstream Sail prelude. */
/* All of the bare-named prelude builtins below are marked weak so a
 * user spec that ships its own definition of the same name overrides
 * the prelude version at link time. Without weak linkage, specs that
 * define their own e.g. `string_length` (or `max`, see above) would
 * fail with `multiple definition` errors. */
__attribute__((weak)) long long string_length(const char *s) {
  if (!s) return 0;
  return (long long)strlen(s);
}

/* Returns 1 if `s` begins with `prefix`, 0 otherwise. */
__attribute__((weak)) int string_startswith(const char *s,
                                            const char *prefix) {
  if (!s || !prefix) return 0;
  size_t pn = strlen(prefix);
  if (strlen(s) < pn) return 0;
  return strncmp(s, prefix, pn) == 0 ? 1 : 0;
}

/* Returns a heap copy of `s` with the first `n` bytes removed. n is
 * clamped to [0, len(s)] so the result is always a valid C string. */
__attribute__((weak)) const char *string_drop(const char *s, long long n) {
  if (!s) return "";
  size_t len = strlen(s);
  if (n < 0) n = 0;
  if ((size_t)n > len) n = (long long)len;
  size_t out_len = len - (size_t)n;
  char *out = (char *)malloc(out_len + 1);
  memcpy(out, s + (size_t)n, out_len);
  out[out_len] = '\0';
  return out;
}

/* Returns a heap copy of the first `n` bytes of `s`. n is clamped
 * to [0, len(s)] so the result is always a valid C string. */
__attribute__((weak)) const char *string_take(const char *s, long long n) {
  if (!s) return "";
  size_t len = strlen(s);
  if (n < 0) n = 0;
  if ((size_t)n > len) n = (long long)len;
  char *out = (char *)malloc((size_t)n + 1);
  memcpy(out, s, (size_t)n);
  out[n] = '\0';
  return out;
}

/* "true" / "false". Returns a static string — callers must not free. */
__attribute__((weak)) const char *string_of_bool(int b) {
  return b ? "true" : "false";
}

/* Decimal rendering, alias for sail_dec_str under the bare prelude name. */
__attribute__((weak)) const char *string_of_int(long long n) {
  return sail_dec_str(n);
}

/* Sail prelude `assert(cond, msg)`. Aborts the process when cond is
 * zero, printing the message to stderr first. The Sail parser
 * desugars `assert(...)` to `sail_assert(...)` so this matches what
 * the SIR Call lowering emits at link time. */
void sail_assert(int cond, const char *msg) {
  if (cond) return;
  fputs("sail: assertion failed: ", stderr);
  if (msg) fputs(msg, stderr);
  fputc('\n', stderr);
  abort();
}

/* Sail prelude `internal_error(msg)`. Always aborts after printing
 * the message. Returns long long so the SIR caller can plug it into
 * any int-typed expression slot — control never returns. */
long long internal_error(const char *msg) {
  fputs("sail: internal error: ", stderr);
  if (msg) fputs(msg, stderr);
  fputc('\n', stderr);
  abort();
}

/* Integer min / max / abs. The Sail prelude exposes these as
 * bare-named builtins; sema gives them precise int-int signatures
 * so the SIR Call lowering picks the right return type. Marked
 * weak so a user-defined `min` / `max` / `abs_int` in spec source
 * overrides the prelude version at link time — without this,
 * specs like test/e2e/control.sail that ship their own `max`
 * fail with "multiple definition" link errors. */
__attribute__((weak)) long long min(long long a, long long b) {
  return a < b ? a : b;
}
__attribute__((weak)) long long max(long long a, long long b) {
  return a > b ? a : b;
}
__attribute__((weak)) long long abs_int(long long n) {
  return n < 0 ? -n : n;
}

/* sail_zeros / sail_ones: produce an i64 of all-zero or all-one
 * bits. Used by Sail's bit-vector helpers when the width is a
 * runtime quantity. We treat them as i64 since the SIR builder
 * doesn't track wide bit-vectors yet. */
long long sail_zeros(int width) { (void)width; return 0; }
long long sail_ones(int width) {
  if (width >= 64) return -1LL;
  return (1LL << width) - 1;
}

/* Sail's negate / pow2 / div / mod / get_slice_int builtins.
 * Called when sail-x86 references them by name and the SIR
 * builder leaves the call as an extern (no inline lowering yet
 * for these specific shapes). All take i64 args and return i64. */
long long negate(long long n) { return -n; }
long long pow2(long long n) {
  if (n < 0) return 0;
  // 2^n for n >= 63 overflows signed 64-bit. Return the largest
  // positive value so comparisons like `quotient >= pow2(64)` in
  // Sail's exec_div correctly evaluate to false (no 64-bit quotient
  // can reach LLONG_MAX). Sail's arbitrary-precision `int` handles
  // these values natively; our 64-bit runtime approximates by
  // saturating at the representable maximum.
  if (n >= 63) return __LONG_LONG_MAX__;
  return 1LL << n;
}
long long quot_round_zero(long long a, long long b) {
  if (b == 0) return 0;
  return a / b;
}
long long rem_round_zero(long long a, long long b) {
  if (b == 0) return 0;
  return a % b;
}
long long get_slice_int(long long len, long long n, long long start) {
  if (len <= 0 || len > 64 || start < 0 || start >= 64) return 0;
  if (len == 64) return (long long)((unsigned long long)n >> start);
  return (n >> start) & ((1LL << len) - 1);
}

const char *sail_string_concat(const char *a, const char *b) {
  size_t la = strlen(a), lb = strlen(b);
  char *out = (char *)malloc(la + lb + 1);
  memcpy(out, a, la);
  memcpy(out + la, b, lb);
  out[la + lb] = '\0';
  return out;
}

void sail_print_endline(const char *s) {
  fputs(s, stdout);
  fputc('\n', stdout);
}

void sail_print(const char *s) {
  fputs(s, stdout);
}

void sail_prerr(const char *s) {
  fputs(s, stderr);
}

void sail_prerr_endline(const char *s) {
  fputs(s, stderr);
  fputc('\n', stderr);
}

void sail_print_int(long long n) {
  printf("%lld\n", n);
}

void sail_print_bits(unsigned long long val, int width) {
  /* Sail prints bitvectors as 0xNN (hex) with width-padded digits. */
  int hex_digits = (width + 3) / 4;
  printf("0x%0*llX\n", hex_digits, val);
}

void sail_exit(int code) {
  exit(code);
}

/* ---- list(int) ---- */

struct sail_list_cell {
  long long head;
  struct sail_list_cell *tail;
};

void *sail_list_nil(void) { return NULL; }

void *sail_list_cons(long long head, void *tail) {
  struct sail_list_cell *c =
      (struct sail_list_cell *)malloc(sizeof(struct sail_list_cell));
  c->head = head;
  c->tail = (struct sail_list_cell *)tail;
  return c;
}

long long sail_list_head(void *list) {
  if (!list) return 0;
  return ((struct sail_list_cell *)list)->head;
}

void *sail_list_tail(void *list) {
  if (!list) return NULL;
  return ((struct sail_list_cell *)list)->tail;
}

int sail_list_is_empty(void *list) { return list == NULL; }

long long sail_list_length(void *list) {
  long long n = 0;
  for (struct sail_list_cell *c = (struct sail_list_cell *)list; c;
       c = c->tail)
    n++;
  return n;
}

/* Bitvector update: replace bit at index `i` with `val` in a 64-bit
 * bitvector. Returns the updated bitvector. */
unsigned long long vector_update(unsigned long long bv, long long i,
                                 unsigned long long val) {
  unsigned long long mask = 1ULL << i;
  if (val & 1)
    return bv | mask;
  else
    return bv & ~mask;
}

/* Bitvector subrange update: replace bits [hi..lo] with `val`. */
unsigned long long vector_update_subrange(unsigned long long bv, long long hi,
                                          long long lo,
                                          unsigned long long val) {
  long long width = hi - lo + 1;
  unsigned long long mask = (width >= 64) ? ~0ULL : ((1ULL << width) - 1);
  bv &= ~(mask << lo);
  bv |= (val & mask) << lo;
  return bv;
}

/* Count leading zeros in a 64-bit value. */
long long count_leading_zeros(unsigned long long val) {
  if (val == 0) return 64;
  return (long long)__builtin_clzll(val);
}

/* Count trailing zeros in a 64-bit value. */
long long count_trailing_zeros(unsigned long long val) {
  if (val == 0) return 64;
  return (long long)__builtin_ctzll(val);
}

/* sizeof — returns the runtime value of a type-level integer constant. */
long long __attribute__((weak)) sail_sizeof(long long n) { return n; }

/* append — concatenate two bitvectors (for non-inlined cases). */
unsigned long long __attribute__((weak)) append(unsigned long long hi,
                                                unsigned long long lo,
                                                long long hi_len,
                                                long long lo_len) {
  return (hi << lo_len) | lo;
}
