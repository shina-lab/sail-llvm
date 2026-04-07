// dec_str / hex_str — int-to-string conversion built-ins.

default Order dec

function main() = {
  print_endline("d42:" ^ dec_str(42));
  print_endline("dn7:" ^ dec_str(-7));
  print_endline("h255:" ^ hex_str(255));
  print_endline("h0:" ^ hex_str(0))
}
