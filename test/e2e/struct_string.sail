// Struct with a string field, passed through a function call.
// Exercises three things that all have to line up correctly:
//  - StructLit identifying its declared struct without an expected type
//  - Str-typed fields surviving the MakeTuple insertvalue chain
//  - Coerce passing through a Str source instead of replacing it with 0
//  - Spec lookup keying on a struct'd tuple so the field accesses in
//    the callee resolve to the right field index.

default Order dec

$include <prelude.sail>
struct Named = { id : int, name : string }

function describe(n : Named) -> string =
  "id=" ^ dec_str(n.id) ^ "/" ^ n.name

val main : unit -> unit

function main() = {
  let alice = struct { id = 1, name = "alice" };
  let bob = struct { id = 2, name = "bob" };
  print_endline(describe(alice));
  print_endline(describe(bob))
}

// EXPECT:
// id=1/alice
// id=2/bob
