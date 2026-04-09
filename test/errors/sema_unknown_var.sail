default Order dec

function f() -> int = {
  let count : int = 42;
  // `coont` is one edit away from `count`. Without the conservative
  // typo check, the unknown name silently became Unknown and the
  // expression's type was lost; the IR builder either crashed or
  // produced garbage. The check only fires when there's a close
  // match in scope, so legitimately-unrecognized names (typevars,
  // bitfield field names, etc.) stay quiet.
  print_int(coont);
  count
}

function main() -> unit = print_int(f())

// EXPECT-ERROR:
// sema_unknown_var.sail:11:13: error: unknown name 'coont'
// sema_unknown_var.sail:11:13: note: did you mean 'count'?
