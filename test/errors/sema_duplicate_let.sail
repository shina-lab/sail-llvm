default Order dec

// Two top-level `let answer = ...` decls. The second silently
// overwrote the first in let_const_value, and any inlined reference
// downstream resolved to the second value with no diagnostic.
let answer : int = 42
let answer : int = 100

function main() -> unit = print_int(answer)

// EXPECT-ERROR:
// sema_duplicate_let.sail:7:1: error: redefinition of let 'answer'
// sema_duplicate_let.sail:6:1: note: previously defined here
