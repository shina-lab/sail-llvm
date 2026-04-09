default Order dec

enum Color = { Red, Green, Blue }

function describe(c : Color) -> string =
  match c {
    Red      => "r",
    Green    => "g",
    // Enum variants are nullary by definition. `Blue(x)` is a typo —
    // the user probably confused enum with union syntax. Without this
    // diagnostic the pattern bound `x` to nothing useful and the IR
    // builder happily lowered the dead arm.
    Blue(x)  => "b"
  }

function main() -> unit = print_endline(describe(Red))

// EXPECT-ERROR:
// sema_enum_variant_with_args.sail:13:5: error: enum variant 'Blue' takes no arguments
