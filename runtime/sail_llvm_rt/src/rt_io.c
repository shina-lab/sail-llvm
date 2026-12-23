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

/* Render a signed __int128 in decimal into `buf` (NUL-terminated).
 * Caller must provide at least 41 bytes. Returns strlen of output. */
static int render_i128_dec(__int128 n, char *buf) {
  if (n == 0) { buf[0] = '0'; buf[1] = 0; return 1; }
  int neg = 0;
  unsigned __int128 u;
  if (n < 0) { neg = 1; u = (unsigned __int128)(-(n + 1)) + 1u; }
  else u = (unsigned __int128)n;
  char tmp[40];
  int len = 0;
  while (u) { tmp[len++] = (char)('0' + (int)(u % 10)); u /= 10; }
  int out = 0;
  if (neg) buf[out++] = '-';
  for (int i = len - 1; i >= 0; i--) buf[out++] = tmp[i];
  buf[out] = 0;
  return out;
}

const char *sail_dec_str(__int128 n) {
  char buf[42];
  render_i128_dec(n, buf);
  size_t len = strlen(buf);
  char *out = (char *)malloc(len + 1);
  memcpy(out, buf, len + 1);
  return out;
}

/* Render an unsigned __int128 into `buf` as `hex_digits` uppercase hex
 * characters (zero-padded), followed by a NUL. Caller must ensure buf
 * has room for hex_digits + 1 bytes. hex_digits is clamped to 32. */
static void render_i128_hex(unsigned __int128 val, int hex_digits, char *buf) {
  if (hex_digits > 32) hex_digits = 32;
  buf[hex_digits] = '\0';
  for (int i = hex_digits - 1; i >= 0; i--) {
    unsigned d = (unsigned)(val & 0xf);
    buf[i] = d < 10 ? (char)('0' + d) : (char)('A' + d - 10);
    val >>= 4;
  }
}

/* Render an unsigned __int128 into `buf` as `width` binary digits
 * (zero-padded), followed by a NUL. Caller must ensure buf has room
 * for width + 1 bytes. width is clamped to 128. */
static void render_i128_bin(unsigned __int128 val, int width, char *buf) {
  if (width > 128) width = 128;
  buf[width] = '\0';
  for (int i = width - 1; i >= 0; i--) {
    buf[i] = (char)('0' + (int)(val & 1u));
    val >>= 1;
  }
}

const char *sail_string_of_bits(unsigned __int128 val, int width) {
  /* Sail formats bitvectors in hex (0x...) when the width is a
   * multiple of 4, else binary (0b...). Widths that don't fit the
   * hex-digit boundary can't be padded with zero-nibble digits
   * without adding phantom bits, so upstream falls back to binary. */
  if (width > 0 && (width % 4) == 0) {
    int hex_digits = width / 4;
    if (hex_digits > 32) hex_digits = 32;
    char *out = (char *)malloc((size_t)hex_digits + 3);
    out[0] = '0';
    out[1] = 'x';
    render_i128_hex(val, hex_digits, out + 2);
    return out;
  }
  int w = width > 0 ? width : 1;
  if (w > 128) w = 128;
  char *out = (char *)malloc((size_t)w + 3);
  out[0] = '0';
  out[1] = 'b';
  render_i128_bin(val, w, out + 2);
  return out;
}

static const char *hex_str_impl(__int128 n, int upper) {
  /* Sail's hex_str prints a "0x" prefix and case-selectable hex with
   * no zero-padding. Shared by both sail_hex_str (lowercase) and
   * hex_str_upper (uppercase).
   *
   * OCaml Sail's int is arbitrary-precision, so `unsigned(bits(N))`
   * always yields a non-negative value and hex_str prints its full
   * positive hex. In sailc int is i128, so `unsigned(bits(128))`
   * whose high bit is set wraps into a negative i128 — the bit
   * pattern is identical but the sign differs. Printing `-0x<abs>`
   * in that case produces output like `-0xa7f8000` that bears no
   * visual resemblance to the underlying bitvector, which is what
   * hex_str is usually called on. For values whose magnitude
   * requires the high bit (i.e. n < 0 under signed i128
   * interpretation), print the full unsigned 128-bit hex pattern
   * instead of a `-` prefix — this matches OCaml Sail's output for
   * the common `hex_str(unsigned(b))` use and still matches for all
   * non-negative i128 inputs. */
  unsigned __int128 u = (unsigned __int128)n;
  char digits[33];
  int len = 0;
  char alpha = upper ? 'A' : 'a';
  if (u == 0) digits[len++] = '0';
  while (u) {
    unsigned d = (unsigned)(u & 0xf);
    digits[len++] = d < 10 ? (char)('0' + d) : (char)(alpha + d - 10);
    u >>= 4;
  }
  size_t total = (size_t)len + 2;
  char *out = (char *)malloc(total + 1);
  size_t p = 0;
  out[p++] = '0';
  out[p++] = 'x';
  for (int i = len - 1; i >= 0; i--) out[p++] = digits[i];
  out[p] = 0;
  return out;
}

const char *sail_hex_str(__int128 n) { return hex_str_impl(n, 0); }
const char *hex_str_upper(__int128 n) { return hex_str_impl(n, 1); }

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
__attribute__((weak)) __int128 string_length(const char *s) {
  if (!s) return 0;
  return (__int128)strlen(s);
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
__attribute__((weak)) const char *string_drop(const char *s, __int128 n) {
  if (!s) return "";
  size_t len = strlen(s);
  long long nn = (long long)n;
  if (nn < 0) nn = 0;
  if ((size_t)nn > len) nn = (long long)len;
  size_t out_len = len - (size_t)nn;
  char *out = (char *)malloc(out_len + 1);
  memcpy(out, s + (size_t)nn, out_len);
  out[out_len] = '\0';
  return out;
}

/* Returns a heap copy of the first `n` bytes of `s`. n is clamped
 * to [0, len(s)] so the result is always a valid C string. */
__attribute__((weak)) const char *string_take(const char *s, __int128 n) {
  if (!s) return "";
  size_t len = strlen(s);
  long long nn = (long long)n;
  if (nn < 0) nn = 0;
  if ((size_t)nn > len) nn = (long long)len;
  char *out = (char *)malloc((size_t)nn + 1);
  memcpy(out, s, (size_t)nn);
  out[nn] = '\0';
  return out;
}

/* "true" / "false". Returns a static string — callers must not free. */
__attribute__((weak)) const char *string_of_bool(int b) {
  return b ? "true" : "false";
}

/* Decimal rendering, alias for sail_dec_str under the bare prelude name. */
__attribute__((weak)) const char *string_of_int(__int128 n) {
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
 * the message. Returns __int128 so the SIR caller can plug it into
 * any int-typed expression slot — control never returns. */
__int128 internal_error(const char *msg) {
  fputs("sail: internal error: ", stderr);
  if (msg) fputs(msg, stderr);
  fputc('\n', stderr);
  abort();
}

/* Sail prelude `unreachable()`. Nullary "this branch can't fire"
 * marker — in well-formed specs it never runs, but if it does we
 * abort with a diagnostic. Return type is polymorphic in upstream;
 * __int128 covers the common int / bits slots at the ABI level. */
__int128 unreachable(void) {
  fputs("sail: unreachable code reached\n", stderr);
  abort();
}

/* Integer min / max / abs. The Sail prelude exposes these as
 * bare-named builtins; sema gives them precise int-int signatures
 * so the SIR Call lowering picks the right return type. Marked
 * weak so a user-defined `min` / `max` / `abs_int` in spec source
 * overrides the prelude version at link time — without this,
 * specs like test/e2e/control.sail that ship their own `max`
 * fail with "multiple definition" link errors. */
__attribute__((weak)) __int128 min(__int128 a, __int128 b) {
  return a < b ? a : b;
}
__attribute__((weak)) __int128 max(__int128 a, __int128 b) {
  return a > b ? a : b;
}
__attribute__((weak)) __int128 abs_int(__int128 n) {
  return n < 0 ? -n : n;
}

/* sail_zeros / sail_ones: produce a bitmask of all-zero or all-one
 * bits. Used by Sail's bit-vector helpers when the width is a
 * runtime quantity. */
__int128 sail_zeros(__int128 width) { (void)width; return 0; }
__int128 sail_ones(__int128 width) {
  int w = (int)width;
  if (w >= 128) return (__int128)-1;
  if (w >= 64) return ((__int128)1 << w) - 1;
  return (1LL << w) - 1;
}

/* Sail's negate / pow2 / div / mod / get_slice_int builtins. */
__int128 negate(__int128 n) { return -n; }
__int128 pow2(__int128 n) {
  if (n < 0 || n >= 127) return 0;
  return (__int128)1 << (int)n;
}
/* Sail `min_int` / `max_int`: bare-named twin of `min` / `max`. */
__int128 min_int(__int128 a, __int128 b) { return a < b ? a : b; }
__int128 max_int(__int128 a, __int128 b) { return a > b ? a : b; }
/* Sail `add_int` / `sub_int` / `mult_int` / `neg_int`: the bare-named
 * arithmetic builtins from `arith.sail`. `+`, `-`, `*`, and unary `-`
 * all lower to these via the prelude's overload set; in sailc we
 * fold the operator form intrinsically but still need the named
 * symbols for direct calls. */
__int128 add_int(__int128 a, __int128 b) { return a + b; }
__int128 sub_int(__int128 a, __int128 b) { return a - b; }
__int128 mult_int(__int128 a, __int128 b) { return a * b; }
__int128 neg_int(__int128 a) { return -a; }
/* Sail `shl_int` / `shr_int`: arithmetic left and right shifts on
 * the `int` type. The shift amount is also an `int` (i128); we
 * clamp negative amounts to zero because C `<<` / `>>` with a
 * negative RHS is undefined. Amounts >= 128 saturate to 0 (logical
 * shift) or -1 / 0 (arithmetic shift right). */
__int128 shl_int(__int128 a, __int128 b) {
  if (b <= 0) return a;
  if (b >= 128) return 0;
  return a << (int)b;
}
__int128 shr_int(__int128 a, __int128 b) {
  if (b <= 0) return a;
  if (b >= 128) return a < 0 ? -1 : 0;
  return a >> (int)b;
}
/* Sail `tdiv_int` / `tmod_int`: truncating-toward-zero division and
 * the corresponding remainder (sign follows the dividend). These are
 * what LLVM `sdiv` / `srem` compute, so the body is just `a / b` /
 * `a % b` on `__int128`. A divide-by-zero guard returns 0 to match
 * the prior helpers and keep well-typed Sail programs from crashing
 * on constructed edge cases. */
__int128 tdiv_int(__int128 a, __int128 b) {
  if (b == 0) return 0;
  return a / b;
}
__int128 tmod_int(__int128 a, __int128 b) {
  if (b == 0) return 0;
  return a % b;
}
/* Legacy names — sail-x86's `model/prelude.sail` `val quot_round_zero`
 * directive references these; keep them live so models that still
 * spell the builtin this way link cleanly. */
__int128 quot_round_zero(__int128 a, __int128 b) {
  return tdiv_int(a, b);
}
__int128 rem_round_zero(__int128 a, __int128 b) {
  return tmod_int(a, b);
}
__int128 quot_positive_round_zero(__int128 a, __int128 b) {
  return tdiv_int(a, b);
}
__int128 rem_positive_round_zero(__int128 a, __int128 b) {
  return tmod_int(a, b);
}
/* Sail `ediv_int` / `emod_int`: Euclidean division. The quotient is
 * `floor(a/b)` when `b > 0` and `ceil(a/b)` when `b < 0`; the
 * remainder is always in `[0, |b|)`. Upstream Sail uses GMP's
 * `mpz_fdiv_q` / `mpz_cdiv_q` here; we emulate that by adjusting the
 * truncated quotient when the truncated remainder carries the
 * dividend's sign. */
__int128 ediv_int(__int128 a, __int128 b) {
  if (b == 0) return 0;
  __int128 q = a / b;
  __int128 r = a - q * b;
  if (r < 0) {
    if (b > 0) q -= 1;
    else q += 1;
  }
  return q;
}
__int128 emod_int(__int128 a, __int128 b) {
  if (b == 0) return 0;
  __int128 r = a % b;
  if (r < 0) {
    if (b > 0) r += b;
    else r -= b;
  }
  return r;
}
__int128 get_slice_int(__int128 len, __int128 n, __int128 start) {
  int l = (int)len, s = (int)start;
  if (l <= 0 || s < 0) return 0;
  if (l > 128) l = 128;
  if (s >= 128) return 0;
  unsigned __int128 un = (unsigned __int128)n;
  un >>= s;
  if (l < 128) {
    unsigned __int128 mask = ((unsigned __int128)1 << l) - 1;
    un &= mask;
  }
  return (__int128)un;
}

/* Popcount / clz / ctz over a masked __int128 value. The Sail names
 * are unary (`sail_popcount(bv)`) but the runtime needs the width to
 * interpret clz/ctz correctly, so the SIR builder synthesises the
 * width argument from the operand's FBits type and routes the call
 * to these `_i`-suffixed helpers. */
__int128 sail_popcount_i(__int128 v, __int128 width) {
  (void)width;
  unsigned __int128 uv = (unsigned __int128)v;
  int count = 0;
  while (uv) { count += (int)(uv & 1u); uv >>= 1; }
  return (__int128)count;
}
__int128 count_leading_zeros_i(__int128 v, __int128 width) {
  if (width <= 0) return 0;
  if (width > 128) width = 128;
  unsigned __int128 uv = (unsigned __int128)v;
  /* Mask off bits above `width` so they don't count as leading. */
  if (width < 128) {
    unsigned __int128 mask = ((unsigned __int128)1 << (int)width) - 1;
    uv &= mask;
  }
  int count = 0;
  for (int i = (int)width - 1; i >= 0; i--) {
    if (uv & ((unsigned __int128)1 << i)) break;
    count++;
  }
  return (__int128)count;
}
__int128 count_trailing_zeros_i(__int128 v, __int128 width) {
  if (width <= 0) return 0;
  if (width > 128) width = 128;
  unsigned __int128 uv = (unsigned __int128)v;
  if (uv == 0) return width;
  int count = 0;
  while ((uv & 1u) == 0) { uv >>= 1; count++; }
  return (__int128)count;
}

/* Sail `set_slice_int(len, val, start, slice)`: splice `len` low
 * bits of `slice` into `val` starting at bit position `start`.
 * Matches upstream's GMP `set_slice_int` bit-by-bit semantics. */
__int128 set_slice_int(__int128 len, __int128 val, __int128 start,
                       __int128 slice) {
  if (len <= 0 || start < 0 || start >= 128) return val;
  int l = (int)len;
  int s = (int)start;
  if (l > 128 - s) l = 128 - s;
  unsigned __int128 mask_at_zero =
      (l >= 128) ? ~(unsigned __int128)0
                 : (((unsigned __int128)1 << l) - 1);
  unsigned __int128 mask = mask_at_zero << s;
  unsigned __int128 slice_low = (unsigned __int128)slice & mask_at_zero;
  return (__int128)(((unsigned __int128)val & ~mask) | (slice_low << s));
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

void sail_print_int(__int128 n) {
  char buf[42];
  render_i128_dec(n, buf);
  puts(buf);
}

void sail_print_bits(unsigned __int128 val, int width) {
  /* Mirror sail_string_of_bits: hex (0x...) for widths that are a
   * multiple of 4, binary (0b...) otherwise. */
  if (width > 0 && (width % 4) == 0) {
    int hex_digits = width / 4;
    if (hex_digits > 32) hex_digits = 32;
    char buf[33];
    render_i128_hex(val, hex_digits, buf);
    printf("0x%s\n", buf);
    return;
  }
  int w = width > 0 ? width : 1;
  if (w > 128) w = 128;
  char buf[129];
  render_i128_bin(val, w, buf);
  printf("0b%s\n", buf);
}

void sail_exit(int code) {
  exit(code);
}

/* ---- lists ---- */

struct sail_list_cell {
  struct sail_list_cell *tail;
  uint64_t size;
  unsigned char head[];
};

void *sail_list_nil(void) { return NULL; }

void *sail_list_cons(const void *head, uint64_t size, void *tail) {
  struct sail_list_cell *c = malloc(sizeof(*c) + size);
  c->tail = tail;
  c->size = size;
  memcpy(c->head, head, size);
  return c;
}

void sail_list_head(void *out, uint64_t size, void *list) {
  // Nested pattern tests can inspect the head before checking for Nil.
  const struct sail_list_cell *c = list;
  if (!c)
    memset(out, 0, size);
  else {
    if (c->size != size) abort();
    memcpy(out, c->head, size);
  }
}

void *sail_list_tail(void *list) {
  if (!list) return NULL;
  return ((struct sail_list_cell *)list)->tail;
}

int sail_list_is_empty(void *list) { return list == NULL; }

int sail_list_equal(void *a, void *b) {
  struct sail_list_cell *p = (struct sail_list_cell *)a;
  struct sail_list_cell *q = (struct sail_list_cell *)b;
  while (p && q) {
    if (p->size != q->size || memcmp(p->head, q->head, p->size)) return 0;
    p = p->tail;
    q = q->tail;
  }
  return p == NULL && q == NULL;
}

__int128 sail_list_length(void *list) {
  __int128 n = 0;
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
__int128 __attribute__((weak)) sail_sizeof(__int128 n) { return n; }

/* append — concatenate two bitvectors (for non-inlined cases). */
unsigned long long __attribute__((weak)) append(unsigned long long hi,
                                                unsigned long long lo,
                                                long long hi_len,
                                                long long lo_len) {
  return (hi << lo_len) | lo;
}
