// Stack-machine calculator: push values onto a register-vector
// stack, then exec_op pops two operands and pushes the result.
// Exercises the previously-broken match-result-type-inference path
// when the match is bound by a let inside a unit-returning
// function (no expected type on the stack).

default Order dec

$include <prelude.sail>
register stack : vector(8, dec, int)
register sp : int = 0

function push(v : int) -> unit = {
  if sp < 8 then {
    stack[sp] = v;
    sp = sp + 1
  }
}

function pop() -> int = {
  if sp > 0 then {
    sp = sp - 1;
    stack[sp]
  } else 0
}

function top() -> int = if sp > 0 then stack[sp - 1] else 0

function exec_op(op : int) -> unit = {
  let b = pop();
  let a = pop();
  let r = match op {
    0 => a + b,
    1 => a - b,
    2 => a * b,
    3 => if b == 0 then 0 else a / b,
    _ => 0
  };
  push(r)
}

val main : unit -> unit

function main() = {
  push(10);
  push(20);
  exec_op(0);   // 10 + 20 = 30
  print_int(top());
  push(5);
  exec_op(2);   // 30 * 5 = 150
  print_int(top());
  push(50);
  exec_op(1);   // 150 - 50 = 100
  print_int(top());
  push(4);
  exec_op(3);   // 100 / 4 = 25
  print_int(top())
}

// EXPECT:
// 30
// 150
// 100
// 25
