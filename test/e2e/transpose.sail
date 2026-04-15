// In-place 3x3 matrix transpose. The inner foreach has a
// dynamic upper bound (\`from 0 to (i - 1)\`) so the inner
// loop count grows with the outer index. Each swap reads two
// cells via grid[i][j] / grid[j][i], swaps them through a
// temporary, and writes back through the deep LHS chain.

default Order dec

$include <prelude.sail>
register matrix : vector(3, dec, vector(3, dec, int))

function transpose() -> unit = {
  foreach (i from 0 to 2) {
    foreach (j from 0 to (i - 1)) {
      let t = matrix[i][j];
      matrix[i][j] = matrix[j][i];
      matrix[j][i] = t
    }
  }
}

function dump() -> unit = {
  foreach (i from 0 to 2) {
    foreach (j from 0 to 2) {
      print_int(matrix[i][j])
    }
  }
}

val main : unit -> unit

function main() = {
  foreach (i from 0 to 2) {
    foreach (j from 0 to 2) {
      matrix[i][j] = i * 3 + j
    }
  };
  print_endline("before:");
  dump();
  transpose();
  print_endline("after:");
  dump()
}

// EXPECT:
// before:
// 0
// 1
// 2
// 3
// 4
// 5
// 6
// 7
// 8
// after:
// 0
// 3
// 6
// 1
// 4
// 7
// 2
// 5
// 8
