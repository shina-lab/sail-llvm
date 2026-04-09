default Order dec

union Maybe = { JustVal : int, NoVal : unit }

function describe(m : Maybe) -> int =
  match m {
    JustVal(v) => v,
    // `JustValu` is one edit away from `JustVal`. The pattern resolves
    // to nothing — neither a union variant, an enum variant, nor any
    // global — so the unknown-constructor check should fire AND
    // the Levenshtein nearest-match should suggest the right name.
    JustValu(v) => v + 1
  }

function main() -> unit = print_int(describe(JustVal(42)))

// EXPECT-ERROR:
// sema_unknown_constructor.sail:12:5: error: unknown constructor 'JustValu'
// sema_unknown_constructor.sail:12:5: note: did you mean 'JustVal'?
