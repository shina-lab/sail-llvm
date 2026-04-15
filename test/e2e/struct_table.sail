// A small key-value table built from a register vector of
// structs. Demonstrates struct LHS assignment via the
// vec[i] = struct {...} path, then a search loop that breaks
// out via a sentinel index, and finally a dump via foreach.

default Order dec

$include <prelude.sail>
struct Entry = { key : int, val_ : int }
register table : vector(4, dec, Entry)

val main : unit -> unit

function main() = {
  table[0] = struct { key = 1, val_ = 100 };
  table[1] = struct { key = 5, val_ = 500 };
  table[2] = struct { key = 9, val_ = 900 };
  table[3] = struct { key = 13, val_ = 1300 };
  // Linear search for key=5; break out by jumping the index past
  // the end on hit.
  var i : int = 0;
  while i < 4 do {
    if table[i].key == 5 then {
      print_int(table[i].val_);
      i = 100
    } else {
      i = i + 1
    }
  };
  // Dump every entry.
  foreach (j from 0 to 3) {
    print_int(table[j].key);
    print_int(table[j].val_)
  }
}

// EXPECT:
// 500
// 1
// 100
// 5
// 500
// 9
// 900
// 13
// 1300
