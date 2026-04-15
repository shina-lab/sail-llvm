// 2D vector update: \`grid[i][j] = value\`. The LHS chain
// Index(Index(Var)) wasn't matched by the existing Index-LHS
// dispatch which only allowed a Var base. Generalised to delegate
// to update_field_chain when the base is a non-Var (Index, Field,
// or any nested chain).

default Order dec

$include <prelude.sail>
register grid : vector(3, dec, vector(3, dec, int))

val main : unit -> unit

function main() = {
  foreach (i from 0 to 2) {
    foreach (j from 0 to 2) {
      grid[i][j] = i * 3 + j
    }
  };
  foreach (i from 0 to 2) {
    foreach (j from 0 to 2) {
      print_int(grid[i][j])
    }
  }
}

// EXPECT:
// 0
// 1
// 2
// 3
// 4
// 5
// 6
// 7
// 8
