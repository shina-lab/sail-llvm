#ifndef SAIL_SEMA_TYPE_CHECK_H
#define SAIL_SEMA_TYPE_CHECK_H

#include <unordered_map>
#include <vector>

#include "ast/ast.h"
#include "driver/diag.h"
#include "sema/type.h"
#include "support/arena.h"
#include "support/intern.h"

namespace sail {

// Result of sema for one file: a symbol table with elaborated function types
// and the AST nodes' `type` fields populated.
struct StructInfo {
  Symbol name;
  // Fields in declaration order. The map gives O(1) lookup by name.
  std::vector<Symbol> field_names;
  std::vector<Type *> field_types;
  std::unordered_map<uint32_t, uint32_t> field_index;
};

struct ElaboratedProgram {
  // function name -> Type* (Fn type)
  std::unordered_map<uint32_t, Type *> globals;
  // function name -> FunDef* (for codegen iteration)
  std::vector<FunDef *> functions;
  // Registered struct definitions, keyed by struct name id.
  std::unordered_map<uint32_t, StructInfo> structs;
};

void type_check(const std::vector<File> &files, Arena &type_arena,
                Interner &interner, DiagEngine &diag,
                ElaboratedProgram *out);

// Look up a builtin (Phase 1: print_endline, etc.)
Type *make_builtin_print_endline(Arena &arena);

}  // namespace sail

#endif
