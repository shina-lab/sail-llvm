default Order dec

// Two `struct Point` declarations. The pass-1a-redo loop in sema
// re-runs StructDef registration to fix up forward references, so
// the dedup happens at the pass-1a call site rather than inside
// register_decl — see the comment there. Structs can't be scattered,
// so cross-decl name collisions are unambiguously typos.
struct Point = { x : int, y : int }
struct Point = { a : bool, b : bool }

function main() -> unit = ()

// EXPECT-ERROR:
// sema_duplicate_struct.sail:9:1: error: redefinition of struct 'Point'
// sema_duplicate_struct.sail:8:1: note: previously defined here
