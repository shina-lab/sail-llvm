default Order dec

$include <prelude.sail>

union exception = { Other : unit, Fault : (bits(8), bits(32)) }

val interrupt : bits(8) -> unit

val dispatch : bits(8) -> unit
function dispatch(code) = interrupt(code)

val execute : bits(8) -> bits(32)
function execute(code) = try {
  dispatch(code);
  0x00000000
} catch {
  Other() => 0xeeeeeeee,
  Fault(n, err) => if n == 0x01 then err else 0xffffffff
}

function main() -> unit = ()
