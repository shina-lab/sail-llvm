#include "sail_rt.h"

/* Thread-local exception state. Set by sail_throw, read+cleared by
 * sail_exn_check_and_clear at try boundaries. */
static __thread int  sail_exn_pending = 0;
static __thread long long sail_exn_tag = 0;

void sail_throw(long long tag) {
  sail_exn_pending = 1;
  sail_exn_tag = tag;
}

int sail_exn_check_and_clear(void) {
  int p = sail_exn_pending;
  sail_exn_pending = 0;
  return p;
}

long long sail_exn_get_tag(void) {
  return sail_exn_tag;
}
