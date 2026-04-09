default Order dec

// `hi` field's high bit is 35 but the parent bitfield is only 32 bits
// wide. Without this check the IR builder used to silently emit a
// slice that read past the end of the underlying bits(32) value.
bitfield Reg : bits(32) = {
  hi : 35 .. 16
}

function main() -> unit = ()

// EXPECT-ERROR:
// sema_bitfield_field_oob.sail:6:1: error: bitfield field 'hi' high bit 35 is out of range for parent width 32
