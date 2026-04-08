default Order dec

register counter : int
register flag : bool

function tick() -> int = {
  counter = counter + 1;
  counter
}

function main() = {
  counter = 0;
  flag = true;
  print_int(tick());
  print_int(tick());
  print_int(tick())
}

// EXPECT:
// 1
// 2
// 3
