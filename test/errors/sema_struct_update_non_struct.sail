default Order dec

function main() -> unit = {
  let n : int = 42;
  // `{ n with ... }` — n is an int, not a struct. The IR builder
  // used to catch this late; sema now flags it at type-check time
  // alongside the other struct diagnostics.
  let r = { n with x = 0 };
  print_int(0)
}

// EXPECT-ERROR:
// sema_struct_update_non_struct.sail:8:11: error: struct update used on a non-struct value
