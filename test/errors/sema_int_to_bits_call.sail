// Passing int where bits('n) is expected at a function call site
// should be a type error. Sail has no implicit int→bits coercion.

default Order dec

val push : forall 'n, 8 <= 'n & 'n <= 64. (implicit('n), bits(64), bits('n)) -> unit
function push(n, addr, data) = ()

function deliver(addr : bits(64), err : int) -> unit =
  push(addr, err)

function main() -> unit = ()

// EXPECT-ERROR:
// error: argument has type int but parameter expects bits
