#include "sail_rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
