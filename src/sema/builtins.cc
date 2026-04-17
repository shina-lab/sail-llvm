#include "sema/builtins.h"

#include <string_view>
#include <unordered_map>

namespace sail {

namespace {

// Flat source-name → BuiltinOp table. Every row here is one accepted
// source spelling; rows whose value is the same op are aliases. The
// table is consulted once per name at dispatch time via the
// unordered_map built below, which keeps lookup O(1) even when the
// table grows.
struct Row {
  std::string_view name;
  BuiltinOp op;
};

// Canonical names, Sail-source aliases, and ocaml/rt spellings. Keep
// aliases grouped next to their canonical form so a reader scanning
// the table can see all source names that collapse to one op.
constexpr Row kBuiltins[] = {
    // Lists
    {"Nil", BuiltinOp::ListNil},
    {"nil", BuiltinOp::ListNil},
    {"Cons", BuiltinOp::ListCons},
    {"head", BuiltinOp::ListHead},
    {"list_head", BuiltinOp::ListHead},
    {"tail", BuiltinOp::ListTail},
    {"list_tail", BuiltinOp::ListTail},
    {"is_empty", BuiltinOp::ListIsEmpty},
    {"list_is_empty", BuiltinOp::ListIsEmpty},
    {"list_length", BuiltinOp::ListLength},
    {"length_list", BuiltinOp::ListLength},

    // Strings
    {"string_of_bits", BuiltinOp::StringOfBits},
    {"BitStr", BuiltinOp::StringOfBits},
    {"bits_str", BuiltinOp::StringOfBits},
    {"hex_bits_str", BuiltinOp::StringOfBits},
    {"string_of_int", BuiltinOp::StringOfInt},
    {"string_of_bool", BuiltinOp::StringOfBool},
    {"dec_str", BuiltinOp::StringDecStr},
    {"hex_str", BuiltinOp::StringHexStr},
    {"concat_str", BuiltinOp::StringConcat},
    {"string_append", BuiltinOp::StringConcat},
    {"string_length", BuiltinOp::StringLength},
    {"string_startswith", BuiltinOp::StringStartswith},
    {"string_drop", BuiltinOp::StringDrop},
    {"string_take", BuiltinOp::StringTake},
};

// Built once on first call; lookup is O(1). Using a function-local
// static side-steps static-initialization ordering issues.
const std::unordered_map<std::string_view, BuiltinOp> &builtin_table() {
  static const std::unordered_map<std::string_view, BuiltinOp> *m = [] {
    auto *out = new std::unordered_map<std::string_view, BuiltinOp>();
    for (const Row &r : kBuiltins)
      out->emplace(r.name, r.op);
    return out;
  }();
  return *m;
}

} // namespace

BuiltinOp lookup_builtin(std::string_view name) {
  const auto &m = builtin_table();
  auto it = m.find(name);
  return it == m.end() ? BuiltinOp::None : it->second;
}

} // namespace sail
