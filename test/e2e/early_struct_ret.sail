// Multiple early returns of a struct value, including from
// inside a nested if. Each return constructs a fresh struct
// literal. Locks in StructLit-as-return-value through the
// early-return path with multiple bailout points.

default Order dec

$include <prelude.sail>
struct Maybe = { ok : bool, val_ : int }

function safe_op(a : int, b : int, op : int) -> Maybe = {
  if op == 1 then return struct { ok = true, val_ = a + b };
  if op == 2 then {
    if b == 0 then return struct { ok = false, val_ = 0 };
    return struct { ok = true, val_ = a / b }
  };
  struct { ok = false, val_ = 0 }
}

val main : unit -> unit

function main() = {
  let r1 = safe_op(10, 5, 1);
  print_int(if r1.ok then 1 else 0); print_int(r1.val_);
  let r2 = safe_op(10, 5, 2);
  print_int(if r2.ok then 1 else 0); print_int(r2.val_);
  let r3 = safe_op(10, 0, 2);
  print_int(if r3.ok then 1 else 0); print_int(r3.val_);
  let r4 = safe_op(10, 5, 99);
  print_int(if r4.ok then 1 else 0); print_int(r4.val_)
}

// EXPECT:
// 1
// 15
// 1
// 2
// 0
// 0
// 0
// 0
