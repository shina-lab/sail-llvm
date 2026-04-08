#ifndef SAIL_SEMA_TYPE_H
#define SAIL_SEMA_TYPE_H

#include <cstdint>

#include "support/arena.h"
#include "support/intern.h"

namespace sail {

// Phase 1: minimal semantic types. Phase 2 replaces this with hash-consed
// types in a TypeArena (see plan).
enum class TypeKind : uint8_t {
  Unit,
  Bool,
  Int,
  String,
  Bits,        // fixed-width
  Tuple,
  Fn,
  Vector,      // fixed-size array of T (length in `width`)
  Union,       // tagged union; struct_name_id identifies the UnionInfo
  List,        // singly-linked list of T (children[0] = element type)
  Unknown,
};

struct Type {
  TypeKind kind = TypeKind::Unknown;
  // Bits width (for kind == Bits).
  int64_t width = 0;
  // Tuple elements / fn params.
  Type *const *children = nullptr;
  uint32_t n_children = 0;
  // Fn return.
  Type *result = nullptr;
  // For Tuple types that originated from a struct definition: the
  // struct's interned name id (0 = anonymous tuple).
  uint32_t struct_name_id = 0;
};

inline bool type_eq(const Type *a, const Type *b) {
  if (a == b) return true;
  if (!a || !b) return false;
  if (a->kind != b->kind) return false;
  if (a->kind == TypeKind::Bits) return a->width == b->width;
  if (a->kind == TypeKind::Tuple || a->kind == TypeKind::Fn) {
    if (a->n_children != b->n_children) return false;
    for (uint32_t i = 0; i < a->n_children; i++)
      if (!type_eq(a->children[i], b->children[i])) return false;
    if (a->kind == TypeKind::Fn) return type_eq(a->result, b->result);
  }
  return true;
}

const char *type_name(TypeKind k);

}  // namespace sail

#endif
