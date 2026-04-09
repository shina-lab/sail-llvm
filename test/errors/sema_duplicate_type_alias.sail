default Order dec

// Two `type Word = ...` declarations. The second body would silently
// overwrite the first in out_->type_aliases, and any use of `Word`
// downstream would resolve to whichever body the user didn't expect.
type Word = bits(32)
type Word = bits(64)

function main() -> unit = ()

// EXPECT-ERROR:
// sema_duplicate_type_alias.sail:7:1: error: redefinition of type 'Word'
// sema_duplicate_type_alias.sail:6:1: note: previously defined here
