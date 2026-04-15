// `try { go(N(0)) } catch { _ => -1 }` returned 0 instead of -1.
// `go` is an implicit-clause function whose first clause throws and
// whose second clause returns an int. sema's check_expr Try case
// computed the result type from the body's sema type and the catch
// arms — but `go(...)` resolves to an unannotated clause-merged
// function whose global type is `fn(?) -> ?`, so body_t was
// Unknown. The catch arm `-1` (a Call to the unary `neg`) also
// inferred to Unknown. Sema returned Unknown for the whole try,
// the SIR Try handler then read result_ty as Unit (no slot was
// allocated), and the catch arm's value was discarded — the join
// printed the success path's #0 tuple field, which is 0 on the
// throw path.
//
// Fix: the SIR Try handler now has the same body-inference fallback
// as the Match handler. When sema_ty / expected_ty_stack_ collapse
// to Unit and we're inside a function body (cur_fd_ is set), walk
// the success body via infer_body_return_type first and then each
// catch arm body, picking the first non-Unit type for the result
// slot. The constructor-pattern binding walker on the inferred
// callee's body resolves the result type correctly.

default Order dec

$include <prelude.sail>
union pkt = { N : int }

function go(N(0)) = throw 999
function go(N(n)) = n * 10

val main : unit -> unit

function main() = {
    print_int(try { go(N(5)) } catch { _ => -1 });   // 50
    print_int(try { go(N(0)) } catch { _ => -1 });   // -1
    print_int(try { go(N(7)) } catch { _ => -1 })    // 70
}

// EXPECT:
// 50
// -1
// 70
