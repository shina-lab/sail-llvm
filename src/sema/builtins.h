#ifndef SAIL_SEMA_BUILTINS_H
#define SAIL_SEMA_BUILTINS_H

#include <string_view>

#include "support/types.h"

namespace sail {

// Enumerated tag for every Sail source name the compiler has to
// dispatch on (list/string/vector/etc. prelude ops, and a handful of
// type-level operators like sizeof/constraint).
//
// A single source of truth for "is this a builtin, and which one" —
// replaces the if-chains on `std::string_view` names that used to be
// scattered across sir_build.cc's return-type inference, pattern
// tests, pattern bindings, and call lowering. Aliases (e.g. `Nil` /
// `nil`, `head` / `list_head`) both resolve to the same BuiltinOp
// here, so each dispatch site pattern-matches on the enum instead of
// repeating the alias list.
//
// Compilers that mean to add a builtin add an entry here, one row to
// builtins.cc's table, and switch on it at each use site. Unhandled
// cases are caught at compile time by -Wswitch-enum.
enum class BuiltinOp : u8 {
  // Not a builtin — fall through to whatever the caller's default path is.
  None,

  // list('a) constructors and destructors. All lower to calls into the
  // sail_list_* runtime helpers.
  ListNil,     // "Nil", "nil"  : forall 'a. unit -> list('a)
  ListCons,    // "Cons"        : forall 'a. 'a * list('a) -> list('a)
  ListHead,    // "head", "list_head"
  ListTail,    // "tail", "list_tail"
  ListIsEmpty, // "is_empty", "list_is_empty"
  ListLength,  // "list_length", "length_list"

  // String formatting and accessors. All produce or consume sail_string
  // runtime values; most are thin wrappers over the sail_* C helpers.
  StringOfBits,     // "string_of_bits", "BitStr", "bits_str"
  StringOfInt,      // "string_of_int"
  StringOfBool,    // "string_of_bool"
  StringDecStr,    // "dec_str"
  StringHexStr,    // "hex_str"
  StringConcat,    // "concat_str", "string_append"
  StringLength,    // "string_length"
  StringStartswith, // "string_startswith"
  StringDrop,      // "string_drop"
  StringTake,      // "string_take"
};

// Map a Sail source name to the BuiltinOp it denotes. Returns
// BuiltinOp::None for names that aren't registered here. The mapping
// is the canonical place where source-level aliases (e.g. `Nil` /
// `nil`) resolve to the same op.
BuiltinOp lookup_builtin(std::string_view name);

} // namespace sail

#endif
