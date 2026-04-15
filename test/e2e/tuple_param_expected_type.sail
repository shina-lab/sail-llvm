// Tests that when fn_global stores multi-parameter functions as a single
// Tuple child (e.g. `(int, bits(16)) -> unit`), the expected type is
// correctly propagated to nested calls used as arguments.
//
// This catches a bug where `f(idx, v(x))` where `f` takes
// `(int, bits(16))` would not propagate the bits(16) expected type
// to `v(x)`, causing `v(x)` to default to 64-bit width.

default Order dec

$include <prelude.sail>
register R : bits(64) = 0x0000000000000000
register OUT : bits(64) = 0x0000000000000000

val read_val : forall 'n, 'n in {8, 16, 32, 64}. (implicit('n), int) -> bits('n)
function read_val(n, idx) = R['n - 1 .. 0]

val store_result : (int, bits(16)) -> unit
function store_result(idx, v) = {
  OUT = zero_extend(v)
}

val main : unit -> unit

function main() = {
  R = 0xDEADBEEFCAFE1234;
  // The call store_result(0, read_val(1)) should infer read_val
  // width as 16 (from store_result's second parameter type).
  store_result(0, read_val(1));
  // OUT should contain the low 16 bits of R = 0x1234
  let expected : bits(64) = 0x0000000000001234;
  if OUT == expected then
    print_int(1)
  else {
    print_int(0);
    print_bits(OUT)
  }
}

// EXPECT:
// 1
