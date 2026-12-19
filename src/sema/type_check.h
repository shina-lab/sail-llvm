#ifndef SAIL_SEMA_TYPE_CHECK_H
#define SAIL_SEMA_TYPE_CHECK_H

#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ast/ast.h"
#include "driver/diag.h"
#include "sema/type.h"
#include "support/arena.h"
#include "support/config_store.h"
#include "support/intern.h"

namespace sail {

// Result of sema for one file: a symbol table with elaborated function types
// and the AST nodes' `type` fields populated.
struct StructInfo {
  // Retain the original field types for parameter substitution at App sites.
  const Decl *decl = nullptr;
  // Fields in declaration order. The map gives O(1) lookup by name.
  std::vector<Symbol> field_names;
  std::vector<Type *> field_types;
  std::unordered_map<u32, u32> field_index;
};

// Enum information: ordered list of variant names. Per-variant tag
// values are looked up through the top-level `enum_variant_value` map
// on ElaboratedProgram, not here.
struct EnumInfo {
  std::vector<Symbol> variants;
};

// Union information: variants and their payload types. Per-variant
// tag values are looked up through `union_variant_ref` on
// ElaboratedProgram, which carries (union_id, tag, arity) per variant.
struct UnionVariantInfo {
  Symbol name;
  // Payload element types (empty for nullary variants). Tuples are
  // expanded to their constituents here.
  std::vector<Type *> payload_types;
};

struct UnionInfo {
  std::vector<UnionVariantInfo> variants;
};

struct ElaboratedProgram {
  // function name -> FunDef* (for codegen iteration)
  std::vector<FunDef *> functions;
  // Registered struct definitions, keyed by struct name id.
  std::unordered_map<u32, StructInfo> structs;
  // Registered enum definitions, keyed by enum name id.
  std::unordered_map<u32, EnumInfo> enums;
  // Registered union definitions, keyed by union name id.
  std::unordered_map<u32, UnionInfo> unions;
  struct SemaFacts {
    // Sema-owned elaborated types for expressions and patterns. These are
    // keyed by AST node identity and let downstream passes consume
    // semantic facts without relying on parse-owned `Expr.type` /
    // `Pattern.type` fields. During migration, sema still mirrors these
    // onto the AST nodes for compatibility.
    std::unordered_map<const Expr *, Type *> expr_types;
    std::unordered_map<const Pattern *, Type *> pattern_types;
    // function name -> Type* (Fn type)
    std::unordered_map<u32, Type *> globals;
    // For each enum variant name, the value to substitute when it
    // appears in expression position. Lets the SIR builder lower
    // `Red` (enum variant) as a ConstInt of the right tag.
    std::unordered_map<u32, i64> enum_variant_value;
    // variant name id -> (union name id, tag, payload arity)
    struct UnionVariantRef {
      u32 union_id;
      i64 tag;
      u32 arity;
    };
    std::unordered_map<u32, UnionVariantRef> union_variant_ref;
    // Set of union name ids that were created from `newtype` declarations.
    // These are transparent single-variant wrappers that should be
    // auto-unwrapped at call sites.
    std::unordered_set<u32> newtype_unions;
    // Type aliases: alias name id -> the AST TypeNode it expands to.
    std::unordered_map<u32, TypeNode *> type_aliases;
    // Type-parameter names for parameterised aliases (e.g. `type
    // MyResult('a : Type) = result('a, ExceptionType)` keeps ['a] here).
    // lower_type_node walks the alias body substituting App args in
    // their declared order.
    std::unordered_map<u32, std::vector<Symbol>> type_alias_params;
    // Registers: name id -> declared type. Become LLVM globals.
    std::unordered_map<u32, Type *> registers;
    // Optional initializer expression for a register.
    std::vector<std::pair<u32, Expr *>> register_init;
    // Bitfields: name id -> field name id -> (hi, lo) bit range, plus width.
    struct BitfieldInfo {
      u32 width = 0;
      std::unordered_map<u32, std::pair<i32, i32>> field_range;
    };
    std::unordered_map<u32, BitfieldInfo> bitfields;
    // Mk_<name> mangled-name id -> bitfield name id.
    std::unordered_map<u32, u32> bitfield_mk;
    // Global field name id -> bit range and parent width.
    struct BitfieldFieldRange {
      i32 hi;
      i32 lo;
      u32 parent_width;
    };
    std::unordered_map<u32, BitfieldFieldRange> bitfield_field;
    // Overload sets and related reverse indices.
    std::unordered_map<u32, std::vector<u32>> overloads;
    std::unordered_set<u32> overload_has_user_alt;
    std::unordered_map<u32, u32> overload_set_of_alt;
    // Only value-level lets, in source order. let_const_value also
    // contains numeric type aliases, which have no C++ value binding.
    std::vector<Symbol> constant_lets;
    // Top-level `let` constant caches.
    std::unordered_map<u32, i64> let_const_value;
    std::unordered_map<u32, u32> let_const_width;
    std::unordered_map<u32, Expr *> let_decl_expr;
    // Interprocedural throw and typevar facts.
    std::unordered_set<u32> may_throw_funcs;
    std::unordered_map<u32, std::unordered_map<u32, std::vector<i64>>>
        fn_typevar_sets;
    std::unordered_map<const Expr *, std::vector<std::pair<u32, i64>>>
        call_typevar_bindings;
    // Function name id -> FunDef *.
    std::unordered_map<u32, FunDef *> funcs_by_name;
    // Source-level callable declarations that form the public C++ API.
    // This is intentionally narrower than `globals`: globals is the
    // type environment, while exported_funcs is the wrapper / linkage ABI.
    std::unordered_set<u32> exported_funcs;
    // Names declared with the bidirectional mapping form — either
    // `val name : A <-> B` or `mapping name : A <-> B = { ... }`.
    // sema tolerates arg-type mismatches on calls to these names when
    // the arg types fit the other direction, letting sail-riscv's
    // assembly mappings compile even when the clauses aren't flippable
    // enough to synthesise a real `_backwards` FunDef.
    std::unordered_set<u32> mapping_forwards;
  };

  SemaFacts facts;
};

void type_check(const std::vector<File> &files, Arena &type_arena,
                Interner &interner, DiagEngine &diag,
                const ConfigStore &config, ElaboratedProgram *out);

} // namespace sail

#endif
