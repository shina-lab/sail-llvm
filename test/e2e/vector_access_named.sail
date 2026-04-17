// `vector_access(v, i)` / `vector_update(v, i, x)` — named forms of
// the surface `v[i]` / `[v with i = x]`. sema lists both.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  var v : vector(8, int) = vector_init(0);
  v = vector_update(v, 2, 100);
  v = vector_update(v, 5, 200);
  print_int(vector_access(v, 0));   // 0
  print_int(vector_access(v, 2));   // 100
  print_int(vector_access(v, 5))    // 200
}

// EXPECT:
// 0
// 100
// 200
