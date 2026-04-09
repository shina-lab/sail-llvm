default Order dec

// Two `register` declarations for `r`. The second silently overwrote
// the first in out_->registers, and the initializer list grew a stale
// entry that ran at startup. Catch the typo at decl time.
register r : int
register r : int

function main() -> unit = ()

// EXPECT-ERROR:
// sema_duplicate_register.sail:7:1: error: redefinition of register 'r'
// sema_duplicate_register.sail:6:1: note: previously defined here
