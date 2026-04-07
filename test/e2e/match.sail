default Order dec

function classify(n : int) -> int =
  match n {
    0 => 100,
    1 => 200,
    2 => 300,
    other => other * 10
  }

function main() = {
  print_int(classify(0));
  print_int(classify(1));
  print_int(classify(2));
  print_int(classify(7))
}
