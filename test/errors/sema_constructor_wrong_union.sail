default Order dec

union Maybe = { JustVal : int, NoVal : unit }
union Either = { LeftV : int, RightV : int }

function describe(m : Maybe) -> int =
  match m {
    JustVal(v) => v,
    // `LeftV` belongs to `Either`, not `Maybe`. The pattern would
    // otherwise silently bind nothing and the IR builder would emit
    // a dead arm with no source location.
    LeftV(x)   => x
  }

function main() -> unit = print_int(describe(JustVal(42)))

// EXPECT-ERROR:
// sema_constructor_wrong_union.sail:12:5: error: constructor 'LeftV' does not belong to union 'Maybe'
// sema_constructor_wrong_union.sail:12:5: note: 'LeftV' is a variant of union 'Either'
