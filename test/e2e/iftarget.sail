default Order dec
$include <prelude.sail>

$iftarget lean
$define PROOF
$else
$iftarget cpp c
$define EMULATOR
$endif
$endif

$ifdef EMULATOR
$ifndef PROOF
function mode() -> int = 1
$endif
$else
function mode() -> int = 2
$endif

val main : unit -> unit
function main() = print_int(mode())

// EXPECT:
// 1
