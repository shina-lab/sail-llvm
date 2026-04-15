// In-place vector element update on a register and a mutable local.
// `mem[i] = ...` was previously dropped silently because Index was not
// a recognised LHS form in the Assign lowering.

default Order dec

$include <prelude.sail>
register mem : vector(8, dec, int)

val main : unit -> unit

function main() = {
  foreach (i from 0 to 7)
    mem[i] = i * i;
  foreach (i from 0 to 7)
    print_int(mem[i]);
  var local : vector(4, dec, int) = [0, 0, 0, 0];
  local[0] = 10;
  local[1] = 20;
  local[2] = 30;
  local[3] = 40;
  local[0] = 100;
  local[2] = local[1] + local[3];
  foreach (i from 0 to 3)
    print_int(local[i])
}

// EXPECT:
// 0
// 1
// 4
// 9
// 16
// 25
// 36
// 49
// 100
// 20
// 60
// 40
