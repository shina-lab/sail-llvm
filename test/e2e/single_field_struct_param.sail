// `function f(o : Outer) -> int = o.mid.f` where Outer is a single-
// field struct (`struct Outer = { mid : Inner }`) and Inner has the
// same arity as the function (one) failed sema with "no field 'mid'
// on struct 'Inner'". The function param `o` was being silently
// rebound to Inner instead of Outer, so any field access on `o`
// looked up the wrong fields.
//
// Root cause: check_fundef has a tuple-unwrap path that handles
// Sail's `Fn{Tuple{A,B}}` representation of `(A, B) -> C` — when
// `fn->children[0]` is a Tuple whose arity matches `fd->n_params`,
// it unwraps the tuple and binds each param to an element type.
// That heuristic also fired for a one-arg function whose param
// happens to be a *named struct* with one field, because a single-
// field struct lowers to `Tuple{T}` with `n_children == 1`, which
// matches `fd->n_params == 1`. The unwrap then rebound `o` to
// `Inner` (the struct's first field type) instead of `Outer`.
//
// Fix: only unwrap when `fn->children[0]->struct_name_id == 0`. A
// non-zero struct_name_id means the tuple is a real named struct
// the user wrote in source, and unwrapping it discards the struct
// identity.
//
// Adjacent variants exercised below:
//   * single-field outer wrapping a single-field inner (the
//     original failure shape);
//   * three-level chain `o.mid.inner.f`;
//   * unrelated multi-field outer with a one-field inner to
//     confirm the unwrap still doesn't fire when arities mismatch.

default Order dec

$include <prelude.sail>
struct OneInner = { f : int }
struct OneOuter = { mid : OneInner }

struct Mid3 = { inner : OneInner }
struct DeepOuter = { deep : Mid3 }

struct MultiOuter = { a : OneInner, b : int }

function get_f(o : OneOuter) -> int = o.mid.f

function get_deep(o : DeepOuter) -> int = o.deep.inner.f

function get_a_f(o : MultiOuter) -> int = o.a.f

val main : unit -> unit

function main() = {
    print_int(get_f(struct { mid = struct { f = 42 } }));   // 42
    print_int(get_f(struct { mid = struct { f = 0 } }));    // 0

    print_int(get_deep(struct { deep = struct { inner = struct { f = 7 } } }));  // 7

    print_int(get_a_f(struct { a = struct { f = 99 }, b = 0 }))   // 99
}

// EXPECT:
// 42
// 0
// 7
// 99
