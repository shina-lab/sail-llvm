// Fluent struct update chain. The bug: when a function had a single
// param of a struct type that itself happened to be a 1-field struct
// (e.g. \`function f(b : Builder)\` where Builder = { value : int }),
// the spec builder mistook the struct for a tuple-wrapped param and
// destructured it field-by-field, binding the source param to the
// first FIELD instead of the whole struct. The body's
// \`{ b with value = ... }\` then saw b as an int and errored out.
//
// The fix: skip the tuple-wrapper unwrap and the destructure when
// params[0] has a struct_name_id (it's a real named struct, not a
// Sail multi-param tuple wrapper).

default Order dec

$include <prelude.sail>
struct Builder = { value : int }
function set_v(b : Builder, v : int) -> Builder = { b with value = v }
function add_v(b : Builder, n : int) -> Builder = { b with value = b.value + n }
function double_v(b : Builder) -> Builder       = { b with value = b.value * 2 }

val main : unit -> unit

function main() = {
  let init = struct { value = 0 };
  let r = double_v(add_v(set_v(init, 5), 10));
  print_int(r.value)
}

// EXPECT:
// 30
