default Order dec

$include <prelude.sail>
register OUT : bits(512) = 0x0

val main : unit -> unit

function main() = {
  let x : bits(256) =
    0x0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef;
  OUT = zero_extend(x);
  if OUT[255..0] == x & OUT[511..256] == 0x0 then
    print_int(1)
  else {
    print_int(0);
    print_bits(OUT[255..0]);
    print_bits(OUT[511..256])
  }
}

// EXPECT:
// 1
