default Order dec

// Two non-clause function definitions of the same name. The first body
// would otherwise be silently overwritten by the second. `function clause`
// repetition is legal — only colliding regular `function` definitions
// are the bug this catches.
function foo() = 1
function foo() = 2

// EXPECT-ERROR:
// sema_duplicate_function.sail:8:1: error: redefinition of function 'foo'
// sema_duplicate_function.sail:7:1: note: previously defined here
