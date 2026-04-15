// Regression: a `let` introduced inside a sub-block leaked its
// binding past the end of the block, shadowing the outer-scope name
// for the rest of the enclosing block. The Block lowering walked its
// children in sequence and inserted let-bound names into locals_ but
// never popped them on exit, so a nested
//   { let x = 100; print_int(x) }
// inside an outer block where x was already bound left locals_[x]
// pointing at the inner 100 even after control returned to the
// outer block.
//
// Fix: snapshot locals_ on Block entry and restore it on exit.
// Mutation through allocas (var/assign) survives the restore because
// stores write to the alloca, not to the locals_ map entry.

default Order dec

$include <prelude.sail>
function shadow_in_subblock() -> int = {
  let x : int = 1;
  {
    let x : int = 100;
    print_int(x)        // 100
  };
  x                     // 1 (outer x restored)
}

function shadow_after_let() -> int = {
  let x : int = 1;
  let r = {
    let x : int = 10;
    let y = x;
    let x : int = 100;
    y + x               // 110
  };
  print_int(r);
  x                     // 1
}

// `var` shadowing follows the same rule: the inner var lives only
// inside its block; the outer var must survive unmodified once we
// leave the inner scope.
function shadow_var_in_subblock() -> int = {
  var outer : int = 5;
  {
    var outer : int = 100;
    outer = outer + 1
  };
  outer                  // 5
}

val main : unit -> unit

function main() = {
  print_int(shadow_in_subblock());     // 1
  print_int(shadow_after_let());       // 1
  print_int(shadow_var_in_subblock())  // 5
}

// EXPECT:
// 100
// 1
// 110
// 1
// 5
