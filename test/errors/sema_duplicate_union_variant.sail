default Order dec

union Shape = {
  Circle : int,
  Square : int,
  Circle : int,
}

function main() -> unit = ()

// EXPECT-ERROR:
// sema_duplicate_union_variant.sail:3:1: error: duplicate variant 'Circle' in union 'Shape'
