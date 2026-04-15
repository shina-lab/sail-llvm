// Verifies that the exception return ABI works correctly.
// The may-throw 2-tuple {T, exn_tag} must fit in two registers
// so the calling convention matches between LLVM and C.

default Order dec

$include <prelude.sail>
union exception = {
  Fault : (int, int),
  Overflow : unit,
}

function risky_div(a : int, b : int) -> int = {
  if b == 0 then throw Fault(a, 0);
  a / b
}

function maybe_overflow(x : int) -> int = {
  if x > 100 then throw Overflow();
  x * 2
}

val main : unit -> unit

function main() = {
  // Normal return path
  let r1 = try { risky_div(10, 2) } catch { Fault(_, _) => -1, Overflow() => -2 };
  print_int(r1);

  // Exception path (Fault)
  let r2 = try { risky_div(10, 0) } catch { Fault(a, _) => a, Overflow() => -2 };
  print_int(r2);

  // Exception path (Overflow)
  let r3 = try { maybe_overflow(200) } catch { Fault(_, _) => -1, Overflow() => -99 };
  print_int(r3);

  // Nested try-catch
  let r4 = try {
    let x = risky_div(100, 5);
    maybe_overflow(x)
  } catch {
    Fault(_, _) => -1,
    Overflow() => -2,
  };
  print_int(r4)
}

// EXPECT:
// 5
// 10
// -99
// 40
