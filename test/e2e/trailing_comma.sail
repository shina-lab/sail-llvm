// Test trailing comma tolerance in function calls.

default Order dec

function add3(a : int, b : int, c : int) -> int = a + b + c

function main() -> unit = {
  let r = add3(
    1,
    2,
    3,
  );
  print_int(r)
}

// EXPECT:
// 6
