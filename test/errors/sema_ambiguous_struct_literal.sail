default Order dec

struct A = { x : int }
struct B = { x : int }

function main() -> unit = {
  let _ = struct { x = 1 };
  ()
}

// EXPECT-ERROR:
// sema_ambiguous_struct_literal.sail:
// error: ambiguous struct literal matches both
