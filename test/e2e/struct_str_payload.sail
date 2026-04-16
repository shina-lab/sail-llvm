default Order dec
$include <prelude.sail>

struct Info = { tag : int, name : string }

union exception = { Err : Info }

val main : unit -> unit
function main() = {
  try {
    throw(Err(struct { tag = 7, name = "hello" }))
  } catch {
    Err(e) => {
      print_int(e.tag);
      print_endline(e.name)
    }
  }
}

// EXPECT:
// 7
// hello
