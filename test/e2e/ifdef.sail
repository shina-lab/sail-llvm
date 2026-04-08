// `$ifdef NAME ... $else ... $endif` conditional compilation. Real
// Sail specs use this to enable per-dialect features (e.g. $ifdef RVC
// for RISC-V Compressed). We don't track a -D symbol table yet, so the
// simple semantics is: every $ifdef is treated as defined — the
// if-branch is parsed inline, the else-branch is skipped.

default Order dec

$ifdef WHATEVER
function included(x : int) -> int = x + 1
$else
function included(x : int) -> int = x - 1000
$endif

// Nested $ifdef inside the else branch should not terminate the outer
// skip early. We never see the inner else's body either way because
// we always take the if-branch.
$ifdef OUTER
function nested(x : int) -> int = x * 2
$else
$ifdef INNER
function nested(x : int) -> int = x - 100
$endif
function nested(x : int) -> int = x - 200
$endif

function main() = {
  print_int(included(7));   // 8  (took if-branch)
  print_int(nested(5))      // 10 (took if-branch)
}

// EXPECT:
// 8
// 10
