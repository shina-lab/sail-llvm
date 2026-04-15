// Union variant carrying a struct payload — i.e. a payload field whose
// SIR type is itself a Tuple, not a flat scalar. The previous union
// layout (`{i64 tag, i64 * max_payload}`) silently zeroed any payload
// that wasn't an i64-fitting scalar, because the codegen coercion from
// a struct value to an i64 slot fell through to the "Aggregate /
// mismatched: replace with placeholder" branch and substituted null.
// This test pins the new per-variant payload layout that bitcasts the
// payload buffer through the variant's actual struct type, so the
// destructured Point fields survive the round-trip and additional
// scalar variants alongside it still match the right tag.

default Order dec

$include <prelude.sail>
struct Point = { x : int, y : int }

union Shape = {
  Dot     : Point,
  Segment : (Point, Point),
  Solid   : int
}

function area_proxy(s : Shape) -> int =
  match s {
    Dot(p)        => p.x + p.y,
    Segment(a, b) => (b.x - a.x) + (b.y - a.y),
    Solid(n)      => n * 1000
  }

val main : unit -> unit

function main() = {
  let p = struct { x = 3, y = 4 };
  let q = struct { x = 10, y = 20 };
  print_int(area_proxy(Dot(p)));
  print_int(area_proxy(Segment(p, q)));
  print_int(area_proxy(Solid(7)))
}

// EXPECT:
// 7
// 23
// 7000
