// Test $ifndef/$define preprocessor directives.
// $define sets a symbol, $ifndef checks if it's not defined.

default Order dec

$define MY_FLAG

$ifndef MY_FLAG
// This should NOT be compiled since MY_FLAG is defined.
function main() -> unit = print_int(0)
$else
// This SHOULD be compiled.
function main() -> unit = print_int(1)
$endif

// EXPECT:
// 1
