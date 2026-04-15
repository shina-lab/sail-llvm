default Order dec

$include <prelude.sail>
val choose : forall 'n. bits('n) -> bits('n)
function choose(x) = x

val main : unit -> unit

function main() -> unit = {
  let _ : bits(40) = choose(0x123456789a);
  let _ : bits(64) = choose(0x123456789abcdef0);
  ()
}
