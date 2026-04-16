default Order dec
$include <prelude.sail>

register STEP : int
register ACC : int

val take_step : int -> bool
function take_step(n) = {
  STEP = STEP + 1;
  ACC = ACC + n;
  n > 0
}

val main : unit -> unit
function main() = {
  STEP = 0; ACC = 0;
  // Loop that uses && with side effect
  var i : int = 0;
  while i < 5 & take_step(i) do {
    i = i + 1
  };
  // take_step is called while i < 5 is true:
  // i=0: i<5=true, take_step(0) — STEP=1, ACC=0, return false -> exit
  // No more iterations
  print_int(i);
  print_int(STEP);
  print_int(ACC);

  STEP = 0; ACC = 0;
  var j : int = 1;
  while j < 5 & take_step(j) do {
    j = j + 1
  };
  // j=1: j<5=true, take_step(1) — STEP=1, ACC=1, return true -> loop
  // j=2: j<5=true, take_step(2) — STEP=2, ACC=3, return true -> loop
  // j=3: j<5=true, take_step(3) — STEP=3, ACC=6, return true -> loop
  // j=4: j<5=true, take_step(4) — STEP=4, ACC=10, return true -> loop
  // j=5: j<5=false — exit, take_step NOT called
  print_int(j);
  print_int(STEP);
  print_int(ACC)
}

// EXPECT:
// 0
// 1
// 0
// 5
// 4
// 10
