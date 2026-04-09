default Order dec

enum Color = { Red, Green, Red }

function main() -> unit = ()

// EXPECT-ERROR:
// sema_duplicate_enum_variant.sail:3:1: error: duplicate variant 'Red' in enum 'Color'
