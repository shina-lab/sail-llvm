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

void sail_exit(int code) {
  exit(code);
}
