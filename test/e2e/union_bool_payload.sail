// Union variant with a bool payload alongside int payloads. The old
// flat-i64 layout zexted bool to i64 on construction and read it back
// as i64 — which happened to work for true/false roundtripping but
// scrambled when combined with destructured pattern checks against
// literal True / False patterns. The new layout extracts the bool at
// its real i1 type so the pattern arms compare i1 to i1.

default Order dec

$include <prelude.sail>
union Sig = {
  Trip  : bool,
  Count : int,
  Off
}

function describe(s : Sig) -> int =
  match s {
    Trip(true)  => 1,
    Trip(false) => 2,
    Count(n)    => n + 100,
    Off         => 999
  }

val main : unit -> unit

function main() = {
  print_int(describe(Trip(true)));
  print_int(describe(Trip(false)));
  print_int(describe(Count(7)));
  print_int(describe(Off()))
}

// EXPECT:
// 1
// 2
// 107
// 999
