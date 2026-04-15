// A register's initializer references a register declared above
// it. Sail's documented semantics are sequential evaluation in
// declaration order. Previously sema stored register_init in an
// unordered_map, so the SIR builder ran the inits in hash order
// — \`b = a + 1\` would observe a == 0 if b's init ran first.

default Order dec

$include <prelude.sail>
register a : int = 1
register b : int = a + 1
register c : int = a + b
register d : int = a + b + c

val main : unit -> unit

function main() = {
  print_int(a);
  print_int(b);
  print_int(c);
  print_int(d)
}

// EXPECT:
// 1
// 2
// 3
// 6
