default Order dec

function foo(n : int) -> int =
  match n {
    // The scrutinee is an int. A `struct { ... }` pattern can never
    // match — the user probably wanted a different scrutinee or a
    // different pattern shape.
    struct { x = v } => v,
    _                => 0
  }

function main() -> unit = print_int(foo(0))

// EXPECT-ERROR:
// sema_struct_pattern_on_non_struct.sail:8:5: error: struct pattern used on a non-struct value
