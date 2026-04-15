// Wide bitvector registers: bits(80) (x87 long-double width) and
// bits(128) (XMM lane width). Exercises the cpp_emit lowering of
// FBits widths > 64 through clang's `unsigned _BitInt(N)`, plus
// the matching iN getelementptr offsets sailc bakes into the .o.
// The Iter 1 layout asserts catch any size/alignment drift
// between the C++ side and LLVM at compile time.
//
// `main` just prints a constant — the runtime semantics of wide
// bitvector arithmetic is exercised elsewhere; here we only need
// the registers to *exist* in the lowered struct so the wrapper
// pass has wide-bits fields to emit and assert against.

default Order dec

$include <prelude.sail>
register r80  : bits(80)  = 0x000000000000000000FF
register r128 : bits(128) = 0x000000000000000000000000000000AA

val main : unit -> unit

function main() = print_endline("ok")

// EXPECT:
// ok
