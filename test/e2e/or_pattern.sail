// `pat | pat | ...` or-patterns in match arms. Real Sail uses these
// to share a body across multiple alternative patterns:
//
//   match x { 0 | 1 | 2 => "small", _ => "other" }
//
// The parser desugars at parse-arms time into PatKind::Or. The IR
// builder ORs each child's test together; bindings inside
// alternatives are best-effort (only the first child is walked
// for var bindings).

default Order dec

$include <prelude.sail>
function classify(x : int) -> int = match x {
  0 => 0,
  1 | 2 | 3 => 1,
  10 | 20 | 30 => 10,
  _ => -1
}

function describe(c : bits(8)) -> int = match c {
  0x00 | 0xff => 1,
  0x10 | 0x20 | 0x30 | 0x40 => 2,
  _ => 3
}

val main : unit -> unit

function main() = {
  print_int(classify(0));      // 0
  print_int(classify(1));      // 1
  print_int(classify(3));      // 1
  print_int(classify(20));     // 10
  print_int(classify(99));     // -1

  print_int(describe(0x00));   // 1
  print_int(describe(0xff));   // 1
  print_int(describe(0x20));   // 2
  print_int(describe(0x40));   // 2
  print_int(describe(0xab))    // 3
}

// EXPECT:
// 0
// 1
// 1
// 10
// -1
// 1
// 1
// 2
// 2
// 3
