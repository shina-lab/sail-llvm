default Order dec

struct Point = { x : int, y : int }
register origin : Point

function main() -> unit = {
  origin = struct { x = 0, y = 0 };
  // `{ origin with z = 7 }` — `z` doesn't exist on Point. The struct
  // identity is unambiguous (it comes from the base's struct_name_id),
  // so this is a clean diagnostic with no possible false positive.
  origin = { origin with z = 7 };
  print_int(origin.x)
}

// EXPECT-ERROR:
// sema_unknown_struct_update_field.sail:11:12: error: no field 'z' on struct 'Point'
