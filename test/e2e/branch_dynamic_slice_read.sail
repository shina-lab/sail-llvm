type xmmword = bits(128)

val make_xmm : unit -> xmmword
function make_xmm() = {
  var x : xmmword = zeros();
  x[7..0] = 0x73;
  x[15..8] = 0x65;
  x[23..16] = 0x74;
  x[31..24] = 0x73;
  x[39..32] = 0x69;
  x[47..40] = 0x64;
  x[55..48] = 0x00;
  x[63..56] = 0x00;
  x[71..64] = 0x0F;
  x
}

val read_byte_branch : (xmmword, range(0, 15), int) -> bits(8)
function read_byte_branch(x, ub, i) = {
  let lo = if ub == 7 then i * 16 else i * 8;
  let hi = if ub == 7 then lo + 15 else lo + 7;
  x[hi .. lo]
}

val main : unit -> unit

function main() -> unit = {
  let x = make_xmm();
  print_endline("b5=" ^ dec_str(unsigned(read_byte_branch(x, 15, 5))));
  print_endline("b6=" ^ dec_str(unsigned(read_byte_branch(x, 15, 6))));
  print_endline("b7=" ^ dec_str(unsigned(read_byte_branch(x, 15, 7))));
  print_endline("b8=" ^ dec_str(unsigned(read_byte_branch(x, 15, 8))));
}

// EXPECT:
// b5=100
// b6=0
// b7=0
// b8=15
