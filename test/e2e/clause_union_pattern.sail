// Test `function clause f CTOR(args) = body` — scattered function
// clause with a union constructor pattern (no parens around the name).

default Order dec

union op = { Add : (int, int), Mul : (int, int) }

scattered function eval
val eval : op -> int

function clause eval Add(a, b) = a + b
function clause eval Mul(a, b) = a * b

end eval

function main() -> unit = {
  print_int(eval(Add(3, 4)));
  print_int(eval(Mul(5, 6)))
}

// EXPECT:
// 7
// 30
