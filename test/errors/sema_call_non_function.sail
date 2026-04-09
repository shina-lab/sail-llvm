default Order dec

let answer : int = 42

function main() -> unit = {
  // `answer` is an int constant, not a function. The IR builder
  // used to silently lower this to garbage; the user got a strange
  // crash with no source location.
  let r = answer(1, 2);
  print_int(r)
}

// EXPECT-ERROR:
// sema_call_non_function.sail:9:11: error: 'answer' is not a function and cannot be called
