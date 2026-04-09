default Order dec

struct Point = { x : int, y : int }
register origin : Point

function main() -> unit = {
  origin = struct { x = 0, y = 0 };
  // `z` is not a field of `Point`. Without this diagnostic the field
  // access used to silently produce an Unknown-typed expression and
  // crash later in IR lowering with no useful source location.
  print_int(origin.z)
}

// EXPECT-ERROR:
// sema_unknown_struct_field.sail:11:13: error: no field 'z' on struct 'Point'
