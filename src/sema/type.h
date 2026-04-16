#ifndef SAIL_SEMA_TYPE_H
#define SAIL_SEMA_TYPE_H

#include <cstdint>

#include "support/arena.h"
#include "support/intern.h"

namespace sail {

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
};

} // namespace sail

#endif
