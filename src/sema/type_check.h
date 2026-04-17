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
  // Sema-owned elaborated types for expressions and patterns. These are
  // keyed by AST node identity and let downstream passes consume
  // semantic facts without relying on parse-owned `Expr.type` /
  // `Pattern.type` fields. During migration, sema still mirrors these
  // onto the AST nodes for compatibility.
  std::unordered_map<const Expr *, Type *> expr_types;
  std::unordered_map<const Pattern *, Type *> pattern_types;
  // function name -> Type* (Fn type)
  std::unordered_map<u32, Type *> globals;
  // function name -> FunDef* (for codegen iteration)
  std::vector<FunDef *> functions;
  // Registered struct definitions, keyed by struct name id.
  std::unordered_map<u32, StructInfo> structs;
  // Registered enum definitions, keyed by enum name id.
  std::unordered_map<u32, EnumInfo> enums;
  // For each enum variant name, the value to substitute when it
  // appears in expression position. Lets the SIR builder lower
  // `Red` (enum variant) as a ConstInt of the right tag.
  std::unordered_map<u32, i64> enum_variant_value;
  // Registered union definitions, keyed by union name id.
  std::unordered_map<u32, UnionInfo> unions;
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
  // Type aliases: alias name id -> the AST TypeNode it expands to. We
  // store the TypeNode rather than the lowered Type so the resolution
  // happens lazily through lower_type_node, which has access to the
  // full registry by the time it's called from a use site.
  std::unordered_map<u32, TypeNode *> type_aliases;
  // Registers: name id -> declared type. Become LLVM globals.
  std::unordered_map<u32, Type *> registers;
  // Optional initializer expression for a register. The SIR builder
  // emits a sail_register_init() function that runs all of these
  // before main. Ordered list (declaration order) so an init that
  // references another register reads its already-stored value.
  std::vector<std::pair<u32, Expr *>> register_init;
  // Bitfields: name id -> field name id -> (hi, lo) bit range, plus
  // the underlying bits(N) width. Used by the SIR builder to lower
  // Mk_<name>(bv) constructors and field-as-slice accessors.
  struct BitfieldInfo {
    u32 width = 0;
    std::unordered_map<u32, std::pair<i32, i32>> field_range;
  };
  std::unordered_map<u32, BitfieldInfo> bitfields;
  // Mk_<name> mangled-name id -> bitfield name id, so the call site
  // can find the underlying width and treat the call as identity.
  std::unordered_map<u32, u32> bitfield_mk;
  // Global field name id -> bit range and parent width. Built from
  // every bitfield's field declarations. Used by Field lowering on a
  // bitfield-typed receiver — the receiver's SIR type is just
  // FBits(N), so we look up the field by its (assumed unique) name.
  struct BitfieldFieldRange {
    i32 hi;
    i32 lo;
    u32 parent_width;
  };
  std::unordered_map<u32, BitfieldFieldRange> bitfield_field;
  // Overload sets: name id -> ordered list of alternative function
  // name ids. Resolution at the call site picks the first alt whose
  // arity matches and whose first param type matches the call's first
  // arg SIR type (good enough for the common Sail overload patterns).
  std::unordered_map<u32, std::vector<u32>> overloads;
  // Overload-set name id -> true iff the set has at least one
  // user-defined alternative (a FunDef in funcs_by_name). Operator-
  // name dispatch in sir_build only routes through the overload set
  // when a user alt exists; otherwise it falls through to the
  // built-in operator lowering. Precomputed here because it's a
  // pure function of the sema tables.
  std::unordered_set<u32> overload_has_user_alt;
  // Top-level `let` constants whose initializer is a simple integer
  // literal: name id -> value. Used by Var lowering to inline the
  // constant rather than emitting a load.
  std::unordered_map<u32, i64> let_const_value;
  // Width annotation for the same constants when they were declared
  // with a `bits(N)` type. 0 means int (no specific width).
  std::unordered_map<u32, u32> let_const_width;
  // Top-level `let` initializer expression kept for non-scalar
  // constants (tuples, structs, anything where we can't fold to a
  // single int). The SIR builder inlines this RHS at each reference
  // site so destructuring or field access sees the real value.
  std::unordered_map<u32, Expr *> let_decl_expr;
  // Set of FunDef name ids whose body can let an exception escape to
  // the caller. Computed by sema after function bodies are checked.
  // A function may throw if its body contains a `throw` OR a call to
  // a may-throw user function, EXCLUDING any sub-expression enclosed
  // by a `try` whose first catch arm is a wildcard pattern (a wildcard
  // fully consumes the throw effect). Selective catches are
  // conservatively treated as not consuming.
  std::unordered_set<u32> may_throw_funcs;
  // Typevar Set constraints from `forall 'n, 'n in {16, 32, 64}` clauses.
  // Maps function name id -> (typevar name id -> set of allowed values).
  // Used by the SIR builder to populate int_var_set_ for parameters whose
  // typevar has a known set constraint, enabling per-value specialization.
  std::unordered_map<u32, std::unordered_map<u32, std::vector<i64>>>
      fn_typevar_sets;
  // Per-Call typevar bindings derived at check time. When a Call
  // references a function whose signature has typevar params (e.g.
  // `bits('n)`), sema matches the call's argument Expr.types against
  // the declared param Types and records the resolved typevar->value
  // bindings here. sir_build reads this at Call lowering time so it
  // doesn't have to re-derive from lowered SIR types.
  //
  // The map is keyed by Expr * (identity) — the caller inspects a
  // Call expression pointer. Bindings are a sorted (typevar_id,
  // value) vector so the spec-cache suffix generation reads them in
  // a deterministic order.
  std::unordered_map<const Expr *, std::vector<std::pair<u32, i64>>>
      call_typevar_bindings;
  // Function name id -> FunDef *. Built by sema as a flat lookup so
  // downstream consumers (the SIR builder) don't have to re-iterate
  // `functions` linearly. Same FunDef* lifetime as `functions`.
  std::unordered_map<u32, FunDef *> funcs_by_name;
  // alt name id -> the overload set name id it belongs to. Reverse of
  // `overloads`; built by sema in one pass so call-site lookups
  // ("am I inside an overload alt?") are O(1).
  std::unordered_map<u32, u32> overload_set_of_alt;
};

void type_check(const std::vector<File> &files, Arena &type_arena,
                Interner &interner, DiagEngine &diag,
                const ConfigStore &config, ElaboratedProgram *out);

} // namespace sail

#endif
