// Implicit-clause function whose body is `Cons(n, Nil())` (where `n`
// is a constructor-pattern binding) silently produced a Unit-
// returning function. The caller's `let l = as_list(N(42))` got Unit
// back instead of a list pointer, and `head(l)` returned 0.
//
// The pre-inference walker handles user union constructors via
// union_variant_for, but Cons / Nil are list builtins not
// registered as union variants. The walker fell through to the
// fn_global lookup, which is also nullptr for the prelude list
// constructors, so the body inferred to Unit and the spec was
// cached at ret=Unit before any callsite looked it up.
//
// Fix: infer_body_return_type's Call case now hardcodes the list
// builtin names (Cons, Nil, nil -> List, head/tail/is_empty/
// list_length -> their respective return types). Same shape as the
// existing string-builtin and unsigned/signed hardcoding.

default Order dec

$include <prelude.sail>
union pkt = { N : int }

function as_list(N(n)) = Cons(n, Nil())

function with_two(N(n)) = Cons(n, Cons(n + 1, Nil()))

val main : unit -> unit

function main() = {
    let l = as_list(N(42));
    print_int(head(l));                                  // 42
    print_int(if is_empty(tail(l)) then 1 else 0);       // 1

    let l2 = with_two(N(10));
    print_int(head(l2));                                 // 10
    print_int(head(tail(l2)));                           // 11
    print_int(if is_empty(tail(tail(l2))) then 1 else 0) // 1
}

// EXPECT:
// 42
// 1
// 10
// 11
// 1
