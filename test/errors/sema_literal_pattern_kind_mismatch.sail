default Order dec

function f(s : string) -> int =
  match s {
    // The scrutinee is a string. Matching it against an integer
    // literal can never succeed — unambiguous typo.
    42 => 1,
    _  => 0
  }

function main() -> unit = print_int(f("hi"))

// EXPECT-ERROR:
// sema_literal_pattern_kind_mismatch.sail:7:5: error: integer literal pattern cannot match this scrutinee
