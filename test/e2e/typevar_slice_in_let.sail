// Repro for the read_far_pointer bug: a polymorphic function whose
// body declares `let d : bits('n + 16) = ...` and then slices `d`
// at indices computed from `'n`. Each call site must get its own
// spec keyed on the typevar binding, and the slice indices must
// fold to concrete literals using the per-spec typevar value.

default Order dec

$include <prelude.sail>
val take_far : forall 'n, 'n in {16, 32}. (int('n), bits('n + 16)) -> (bits(64), bits(16))
function take_far(n, d) =
  (zero_extend(d['n - 1 .. 0]), d['n + 15 .. 'n])

val main : unit -> unit

function main() = {
  // n=16: d is bits(32). d[15..0] = 0xABCD, d[31..16] = 0x1234.
  let (lo16, hi16) = take_far(16, 0x1234ABCD);
  print_bits(lo16);
  print_bits(hi16);
  // n=32: d is bits(48). d[31..0] = 0xCAFEBABE, d[47..32] = 0x0042.
  let (lo32, hi32) = take_far(32, 0x0042CAFEBABE);
  print_bits(lo32);
  print_bits(hi32)
}

// EXPECT:
// 0x000000000000ABCD
// 0x1234
// 0x00000000CAFEBABE
// 0x0042
