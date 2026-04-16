default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  var outer : int = 100;

  // Then-branch introduces a let-in — else branch and post-if must
  // not see the binding.
  let r : int =
    if true then (let outer = 1 in outer * 10)
    else outer;
  print_int(r);       // 10
  print_int(outer);   // 100 (unchanged)

  // Variant: else has a let-in instead
  let s : int =
    if false then outer
    else (let outer = 7 in outer * 100);
  print_int(s);       // 700
  print_int(outer)    // 100 (unchanged)
}

// EXPECT:
// 10
// 100
// 700
// 100
