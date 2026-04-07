default Order dec

function sum_iter(n : int) -> int = {
  var s : int = 0;
  var i : int = 1;
  while i <= n do {
    s = s + i;
    i = i + 1
  };
  s
}

function main() = {
  print_int(sum_iter(10));
  print_int(sum_iter(100))
}
