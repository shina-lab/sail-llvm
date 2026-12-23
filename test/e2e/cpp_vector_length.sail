default Order dec
$include <prelude.sail>

$iftarget cpp
register values : vector(3, bits(8))
$else
register values : vector(2, bits(8))
$endif

val read_first : unit -> bits(8)
function read_first() = values[0]
