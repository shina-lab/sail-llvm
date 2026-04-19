default Order dec

$include <prelude.sail>

val main : unit -> unit

function main() -> unit = {
  let flag : bool = true;
  let os : int = if flag then 64 else 32;
  let a : bits(64) = 0x0000000000000400;
  let b : bits(64) = 0xffffffffffe92edb;
  if os == 64 then {
    let product : int = signed(a) * signed(b);
    let w = get_slice_int(os * 2, product, 0);
    print_bits(w[os * 2 - 1 .. os])
  } else {
    print_endline("wrong-branch")
  }
}

// EXPECT:
// 0xFFFFFFFFFFFFFFFF
