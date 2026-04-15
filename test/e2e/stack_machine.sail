// Tiny postfix calculator. Operations:
//   PUSH n  -> push n on stack
//   ADD     -> pop two, push sum
//   MUL     -> pop two, push product
//   PRT     -> print top of stack (don't pop)

default Order dec

$include <prelude.sail>
register stack0 : int
register stack1 : int
register stack2 : int
register stack3 : int
register stack4 : int
register stack5 : int
register stack6 : int
register stack7 : int
register sp : int

function read_stack(idx : int) -> int =
  if idx == 0 then stack0
  else if idx == 1 then stack1
  else if idx == 2 then stack2
  else if idx == 3 then stack3
  else if idx == 4 then stack4
  else if idx == 5 then stack5
  else if idx == 6 then stack6
  else stack7

function write_stack(idx : int, v : int) -> unit =
  if idx == 0 then stack0 = v
  else if idx == 1 then stack1 = v
  else if idx == 2 then stack2 = v
  else if idx == 3 then stack3 = v
  else if idx == 4 then stack4 = v
  else if idx == 5 then stack5 = v
  else if idx == 6 then stack6 = v
  else stack7 = v

function push(v : int) -> unit = {
  write_stack(sp, v);
  sp = sp + 1
}

function pop() -> int = {
  sp = sp - 1;
  read_stack(sp)
}

function top() -> int = read_stack(sp - 1)

function execute(op : int, arg : int) -> unit = {
  if op == 0 then push(arg)
  else if op == 1 then {
    let b = pop();
    let a = pop();
    push(a + b)
  }
  else if op == 2 then {
    let b = pop();
    let a = pop();
    push(a * b)
  }
  else if op == 3 then print_int(top())
  else ()
}

val main : unit -> unit

function main() = {
  sp = 0;
  // Compute (5 + 7) * (2 + 3) = 60
  execute(0, 5);
  execute(0, 7);
  execute(1, 0);    // ADD -> stack: 12
  execute(0, 2);
  execute(0, 3);
  execute(1, 0);    // ADD -> stack: 12, 5
  execute(2, 0);    // MUL -> stack: 60
  execute(3, 0);    // PRT -> 60
  // Compute 100 + 50 = 150
  execute(0, 100);
  execute(0, 50);
  execute(1, 0);    // ADD
  execute(3, 0)     // PRT -> 150
}

// EXPECT:
// 60
// 150
