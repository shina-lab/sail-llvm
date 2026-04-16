default Order dec
$include <prelude.sail>

struct ErrInfo = { code : int, msg : string }

union exception = {
  MyErr : ErrInfo
}

val main : unit -> unit
function main() = {
  try {
    throw(MyErr(struct { code = 42, msg = "boom" }))
  } catch {
    MyErr(e) => {
      print_int(e.code);
      print_endline(e.msg)
    }
  }
}

// EXPECT:
// 42
// boom
