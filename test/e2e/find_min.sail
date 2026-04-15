// Find the index of the minimum element in a fixed-size int
// vector. Standard while-loop scan with two mutable variables
// (current min and its position). Locks in vector argument
// passing, dynamic vector indexing, and conditional update of
// multiple mutable locals inside the loop.

default Order dec

$include <prelude.sail>
function find_min_pos(v : vector(8, dec, int)) -> int = {
  var min_val : int = v[0];
  var min_pos : int = 0;
  var i : int = 1;
  while i < 8 do {
    if v[i] < min_val then {
      min_val = v[i];
      min_pos = i
    };
    i = i + 1
  };
  min_pos
}

val main : unit -> unit

function main() = {
  let v : vector(8, dec, int) = [50, 30, 70, 20, 90, 10, 80, 40];
  print_int(find_min_pos(v));
  let v2 : vector(8, dec, int) = [1, 2, 3, 4, 5, 6, 7, 8];
  print_int(find_min_pos(v2));
  let v3 : vector(8, dec, int) = [99, 99, 99, 99, 99, 99, 99, 5];
  print_int(find_min_pos(v3))
}

// EXPECT:
// 5
// 0
// 7
