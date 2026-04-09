default Order dec

// Two `bitfield Reg` declarations. The second body would silently
// overwrite the first in out_->bitfields, including its field ranges
// and underlying width. Catch the typo at decl time.
bitfield Reg : bits(32) = {
  lo : 15 .. 0
}
bitfield Reg : bits(64) = {
  lo : 31 .. 0
}

function main() -> unit = ()

// EXPECT-ERROR:
// sema_duplicate_bitfield.sail:9:1: error: redefinition of bitfield 'Reg'
// sema_duplicate_bitfield.sail:6:1: note: previously defined here
