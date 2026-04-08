default Order dec

enum Color = { Red, Green, Blue }

function name_of(c : Color) -> int =
  match c {
    Red => 1,
    Green => 2,
    Blue => 3,
  }

function main() = {
  print_int(name_of(Red));
  print_int(name_of(Green));
  print_int(name_of(Blue))
}

// EXPECT:
// 1
// 2
// 3
