default Order dec
$include <prelude.sail>

val classify : bits(80) -> int
function classify(x) = match x {
  0x12340000000000000001 => 1,
  0x56780000000000000001 => 2,
  _ => 0
}

val matches : bits(256) -> int
function matches(x) = match x {
  0x8000000000000000_0000000000000000_0000000000000000_0000000000000001 => 1,
  _ => 0
}

val main : unit -> unit
function main() = {
  print_int(classify(0x56780000000000000001));
  print_int(classify(0x00000000000000000001));
  print_int(matches(0x8000000000000000_0000000000000000_0000000000000000_0000000000000001))
}

// EXPECT:
// 2
// 0
// 1
