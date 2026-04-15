// `function origin() = struct { x = 0, y = 0 }` (no return annotation,
// no val spec) silently produced a function returning Unit. The
// monomorphic-root return-type pre-inference (see
// clause_merge_unknown_return.sail) walks infer_body_return_type, but
// that walker had no case for ExprKind::StructLit and bottomed out at
// Unit. The cache then pinned the spec at ret=Unit and every callsite
// dropped the body's struct value, so all field reads on the result
// returned zero.
//
// Fix: infer_body_return_type now handles StructLit. It prefers
// sema's elaborated `e->type` (which carries struct_name_id) and
// falls back to a field-set walk over `prog_.structs` for parser-
// merged bodies that arrive without a sema annotation.
//
// Adjacent variants below cover:
//   * single function (non-clause path) returning a struct,
//   * implicit-clause function whose arms each return a struct,
//   * a struct field that is itself a struct (nested layout).

default Order dec

$include <prelude.sail>
struct Pt = { x : int, y : int }

function origin() = struct { x = 0, y = 0 }
function unit_x() = struct { x = 1, y = 0 }
function unit_y() = struct { x = 0, y = 1 }

// Implicit-clause form: clause-merged function whose arms return
// distinct struct values. The clause-merge return-type pre-inference
// must reach the StructLit case via Match-arm walking.
union axis = { X : unit, Y : unit }
function pick(X()) = struct { x = 9, y = 0 }
function pick(Y()) = struct { x = 0, y = 9 }

// Nested struct field: forces the StructLit walk to recurse and
// re-emit the elem types in declaration order.
struct Box = { tl : Pt, br : Pt }
function unit_box() = struct { tl = struct { x = 0, y = 0 },
                               br = struct { x = 1, y = 1 } }

val main : unit -> unit

function main() = {
    let o = origin();
    print_int(o.x); print_int(o.y);

    let xx = unit_x();
    print_int(xx.x); print_int(xx.y);

    let yy = unit_y();
    print_int(yy.x); print_int(yy.y);

    let px = pick(X());
    print_int(px.x); print_int(px.y);

    let py = pick(Y());
    print_int(py.x); print_int(py.y);

    let b = unit_box();
    print_int(b.tl.x); print_int(b.tl.y);
    print_int(b.br.x); print_int(b.br.y)
}

// EXPECT:
// 0
// 0
// 1
// 0
// 0
// 1
// 9
// 0
// 0
// 9
// 0
// 0
// 1
// 1
