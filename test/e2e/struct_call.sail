// Sail file with a struct and a getter, called from C in the test.

default Order dec

$include <prelude.sail>
struct Stats = {
  count : int,
  total : int,
  max : int,
}

function default_stats() -> Stats = struct {
  count = 5,
  total = 100,
  max = 42,
}

function get_count(s : Stats) -> int = s.count
function get_total(s : Stats) -> int = s.total
function get_max(s : Stats) -> int = s.max

// Returns the sum of the three fields of default_stats(), so the C
// caller doesn't need to know the struct layout.
function default_sum() -> int = {
  let s = default_stats();
  get_count(s) + get_total(s) + get_max(s)
}
