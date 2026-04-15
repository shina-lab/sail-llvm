// Reproducer from the sail-x86 investigation: a zero-initialized
// `register ... : vector(16, dec, bits(64))` crashes before `main`
// runs. The bad lowering happens in `sail_register_init`, which builds
// the zero vector with widened integer elements instead of `bits(64)`.

default Order dec

$include <prelude.sail>

register GPR : vector(16, dec, bits(64)) = [
  0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0
]

val main : unit -> unit

function main() = print_int(1)

// EXPECT:
// 1
