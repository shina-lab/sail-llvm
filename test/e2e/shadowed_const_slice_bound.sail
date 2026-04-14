val main : unit -> unit

function main() = {
  let lo : int = 1;
  let lo : int = lo + 1;
  let hi : int = lo + 7;
  let x : bits(16) = 0x1234;
  print_endline(string_of_bits(x[hi .. lo]));
}

// EXPECT:
// 0x8D
