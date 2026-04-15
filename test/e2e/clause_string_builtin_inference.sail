// Implicit-clause function whose body calls a prelude string builtin
// (`dec_str`, `hex_str`, `string_of_bits`, ...) on a constructor-
// pattern binding silently produced a Unit-returning function. main
// then called the result as `print_endline(show(N(42)))` and
// segfaulted because the call returned no string at all and
// print_endline dereferenced garbage.
//
// The pre-inference walker handles arith / cmp / @ / unsigned /
// neg, but the prelude string builtins are registered as overload
// sets rather than concrete globals — so fn_global() came back
// nullptr, the walker fell through to Unit, and the spec was cached
// at ret=Unit before any callsite looked it up.
//
// Fix: infer_body_return_type's Call case now hardcodes the string-
// returning prelude builtin names (`dec_str`, `hex_str`,
// `string_of_int`, `string_of_bits`, `string_of_bool`, `BitStr`,
// `bits_str`) to return Str, plus the int / bool predicates
// (`string_length`, `string_startswith`).
//
// Adjacent variants:
//   * dec_str on int from a constructor binding (the original probe);
//   * hex_str on int (same code path, different name);
//   * string_of_int on int.

default Order dec

$include <prelude.sail>
union pkt = { N : int }

function show_dec(N(n)) = dec_str(n)
function show_hex(N(n)) = hex_str(n)
function show_via(N(n)) = string_of_int(n)

val main : unit -> unit

function main() = {
    print_endline(show_dec(N(42)));        // 42
    print_endline(show_dec(N(-7)));        // -7
    print_endline(show_hex(N(255)));       // 0xff
    print_endline(show_hex(N(0)));         // 0x0
    print_endline(show_via(N(1234)));      // 1234
    print_endline(show_via(N(0)))          // 0
}

// EXPECT:
// 42
// -7
// 0xff
// 0x0
// 1234
// 0
