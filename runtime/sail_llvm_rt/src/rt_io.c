#include "sail_rt.h"
#include <stdio.h>
#include <stdlib.h>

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
