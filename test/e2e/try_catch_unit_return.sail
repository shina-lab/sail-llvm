// A function declared `unit -> unit` that uses try/catch with a
// 2-field exception should still return unit, not a tuple.
// Regression: the SIR builder was inferring the return type from
// the catch arm's destructured exception payload, turning
// `unit -> unit` into `() -> {i64, i64}`.

default Order dec

$include <prelude.sail>
union exception = { Fault : (int, int) }

register r1 : int
register r2 : int

val do_work : unit -> unit
function do_work() = {
  r1 = r1 + 1;
  if r1 == 10 then throw(Fault(42, 99))
}

val step : unit -> unit
function step() = {
  let faulted : bool =
    try {
      do_work();
      false
    } catch {
      Fault(vec, err) => {
        r2 = vec + err;
        true
      },
    };
  if faulted then r1 = 0
}

val main : unit -> unit

function main() -> unit = {
  r1 = 0;
  r2 = 0;
  var i : int = 0;
  while i < 25 do {
    step();
    i = i + 1
  };
  // After 25 steps: r1 increments 1-9, faults at 10, resets to 0,
  // then increments 1-9, faults at 10, resets to 0, then 1-5.
  // r2 should be 42+99=141 after the first fault, then 141 again
  // (overwritten) after the second.
  print_int(r1);   // 5
  print_int(r2)    // 141
}

// EXPECT:
// 5
// 141
