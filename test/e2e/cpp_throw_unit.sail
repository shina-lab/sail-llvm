default Order dec
$include <prelude.sail>
union exception = { Fault : int }
register fail : bool = false

val check : unit -> bool
function check() = if fail then throw Fault(9) else true
