// A union with four variants of arities 0, 1, 2, and 3,
// dispatched via match. Each arm reads the bound payload
// values and updates a register based on them. Locks in the
// flat-i64 union payload representation across all four
// arities, particularly the 3-arg variant.

default Order dec

$include <prelude.sail>
union Inst = {
  Halt : unit,
  Inc  : int,
  Set  : (int, int),
  Cond : (int, int, int)
}

register state : int = 0

function exec(i : Inst) -> bool = {
  match i {
    Halt() => false,
    Inc(d) => { state = state + d; true },
    Set(idx, v) => {
      if idx == 0 then state = v;
      true
    },
    Cond(test_idx, then_v, else_v) => {
      if state == test_idx then state = then_v
      else state = else_v;
      true
    }
  }
}

val main : unit -> unit

function main() = {
  exec(Set(0, 10));
  print_int(state);
  exec(Inc(5));
  print_int(state);
  exec(Inc(-3));
  print_int(state);
  exec(Cond(12, 100, 200));
  print_int(state);
  exec(Cond(99, 1, 2));
  print_int(state)
}

// EXPECT:
// 10
// 15
// 12
// 100
// 2
