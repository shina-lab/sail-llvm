#ifndef SAIL_SEMA_TYPE_H
#define SAIL_SEMA_TYPE_H

#include <cstdint>

#include "support/arena.h"
#include "support/intern.h"

namespace sail {

struct NExp; // defined in ast/ast.h — borrowed as a pointer only.

// Phase 1: minimal semantic types. Phase 2 replaces this with hash-consed
// types in a TypeArena (see plan).
enum class TypeKind : u8 {
  Unit,
  Bool,
  Int,
  String,
  Bits, // fixed-width
  Tuple,
  Fn,
  Vector,   // fixed-size array of T (length in `width`)
  Union,    // tagged union; struct_name_id identifies the UnionInfo
  List,     // singly-linked list of T (children[0] = element type)
  Implicit, // `implicit('n)` param slot — distinct from Unknown so
            // leading-implicit counting doesn't have to double-check
            // against the raw TypeNode. Value-level behaviour is the
            // same as Int (it's a compile-time int auto-filled from
            // the call context).
  Unknown,
  Error, // diagnostic already emitted; suppresses cascading errors
};

struct Type {
  TypeKind kind = TypeKind::Unknown;
  // Distinguish constrained integer types (range, atom, set) from
  // plain int even after expanding aliases.
  bool bounded_int = false;
  // Bits width (for kind == Bits).
  i64 width = 0;
  // Tuple elements / fn params.
  Type *const *children = nullptr;
  u32 n_children = 0;
  // Fn return.
  Type *result = nullptr;
  // For Tuple types that originated from a struct definition: the
  // struct's interned name id (0 = anonymous tuple).
  u32 struct_name_id = 0;
  // Symbolic width / value. Borrows a pointer into the parser arena:
  //   * Bits with `bits('n)` or `bits(nexp)` that didn't fold to a
  //     literal width: carries the width nexp.
  //   * Int coming from IntLit('n)/Atom('n)/Range('n..'m): carries
  //     the int nexp.
  //   * Implicit('n): carries the typevar nexp.
  // nullptr when the source was a plain concrete shape.
  const NExp *nexp = nullptr;
  // Finite value set (for Int coming from `{8, 16, 32, 64}` or a
  // `type name = {...}` alias). Borrows the `set_vals` pointer from
  // the parser arena (same life as the TypeNode it was lowered from).
  const i64 *set_vals = nullptr;
  u32 n_set = 0;
  // Lowered App args for struct/union type applications like
  // `Writemask('n)` or `option(bits(64))`. For structs, `children`
  // holds the lowered FIELD types (with width substitution already
  // applied); `app_args` holds the original App arg Types so
  // consumers can still extract typevars from the arg nexps. For
  // unions, `children` already holds the arg types, so `app_args`
  // aliases `children` there.
  Type *const *app_args = nullptr;
  u32 n_app_args = 0;
};

} // namespace sail

#endif
