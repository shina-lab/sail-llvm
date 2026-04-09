default Order dec

// `x` is declared twice. The second declaration would silently
// overwrite the first in field_index and break field-by-name lookups.
struct Point = { x : int, x : int, y : int }

function main() -> unit = ()

// EXPECT-ERROR:
// sema_duplicate_struct_field.sail:5:1: error: duplicate field 'x' in struct 'Point'
