default Order dec

struct Point = { x : int, y : int }
register origin : Point

function get_x(p : Point) -> int =
  match p {
    // `z` doesn't exist on Point. The scrutinee's struct identity is
    // unambiguous, so this is a clean diagnostic.
    struct { z = v } => v
  }

function main() -> unit = {
  origin = struct { x = 0, y = 0 };
  print_int(get_x(origin))
}

// EXPECT-ERROR:
// sema_unknown_struct_pattern_field.sail:10:5: error: no field 'z' on struct 'Point'
