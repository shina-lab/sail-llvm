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

// Enum information: variant name -> integer tag value.
struct EnumInfo {
  Symbol name;
  std::vector<Symbol> variants;
  // variant name id -> tag value (0..N-1)
  std::unordered_map<uint32_t, int64_t> variant_tag;
};

// Union information: variants and their payload types.
struct UnionVariantInfo {
  Symbol name;
  // Payload element types (empty for nullary variants). Tuples are
  // expanded to their constituents here.
  std::vector<Type *> payload_types;
};

struct UnionInfo {
  Symbol name;
  std::vector<UnionVariantInfo> variants;
  std::unordered_map<uint32_t, int64_t> variant_tag;  // variant id -> tag
  // Maximum payload arity across all variants — used to size the
  // common runtime layout.
  uint32_t max_payload = 0;
};

struct ElaboratedProgram {
  // function name -> Type* (Fn type)
  std::unordered_map<uint32_t, Type *> globals;
  // function name -> FunDef* (for codegen iteration)
  std::vector<FunDef *> functions;
  // Registered struct definitions, keyed by struct name id.
  std::unordered_map<uint32_t, StructInfo> structs;
  // Registered enum definitions, keyed by enum name id.
  std::unordered_map<uint32_t, EnumInfo> enums;
  // For each enum variant name, the value to substitute when it
  // appears in expression position. Lets the SIR builder lower
  // `Red` (enum variant) as a ConstInt of the right tag.
  std::unordered_map<uint32_t, int64_t> enum_variant_value;
  // Registered union definitions, keyed by union name id.
  std::unordered_map<uint32_t, UnionInfo> unions;
  // variant name id -> (union name id, tag, payload arity)
  struct UnionVariantRef {
    uint32_t union_id;
    int64_t tag;
    uint32_t arity;
  };
  std::unordered_map<uint32_t, UnionVariantRef> union_variant_ref;
  // Type aliases: alias name id -> the AST TypeNode it expands to. We
  // store the TypeNode rather than the lowered Type so the resolution
  // happens lazily through lower_type_node, which has access to the
  // full registry by the time it's called from a use site.
  std::unordered_map<uint32_t, TypeNode *> type_aliases;
  // Registers: name id -> declared type. Become LLVM globals.
  std::unordered_map<uint32_t, Type *> registers;
  // Optional initializer expression for a register. The SIR builder
  // emits a sail_register_init() function that runs all of these
  // before main. Ordered list (declaration order) so an init that
  // references another register reads its already-stored value.
  std::vector<std::pair<uint32_t, Expr *>> register_init;
  // Bitfields: name id -> field name id -> (hi, lo) bit range, plus
  // the underlying bits(N) width. Used by the SIR builder to lower
  // Mk_<name>(bv) constructors and field-as-slice accessors.
  struct BitfieldInfo {
    uint32_t width = 0;
    std::unordered_map<uint32_t, std::pair<int32_t, int32_t>> field_range;
  };
  std::unordered_map<uint32_t, BitfieldInfo> bitfields;
  // Mk_<name> mangled-name id -> bitfield name id, so the call site
  // can find the underlying width and treat the call as identity.
  std::unordered_map<uint32_t, uint32_t> bitfield_mk;
  // Global field name id -> (hi, lo, width). Built from every
  // bitfield's field declarations. Used by Field lowering on a
  // bitfield-typed receiver — the receiver's SIR type is just
  // FBits(N), so we look up the field by its (assumed unique) name.
  std::unordered_map<uint32_t, std::tuple<int32_t, int32_t, uint32_t>>
      bitfield_field;
  // Overload sets: name id -> ordered list of alternative function
  // name ids. Resolution at the call site picks the first alt whose
  // arity matches and whose first param type matches the call's first
  // arg SIR type (good enough for the common Sail overload patterns).
  std::unordered_map<uint32_t, std::vector<uint32_t>> overloads;
  // ValSpec / FunDef name id -> the original TypeNode for the
  // function's signature. Stored so the SIR builder can introspect
  // implicit-numeric parameters (`implicit('n)`) — the lowered
  // sema Type loses the typevar name, but the AST node still has
  // it as `width_nexp`. Used by build_specialization to bind the
  // implicit param to the typevar's concrete value at the spec.
  std::unordered_map<uint32_t, const TypeNode *> fn_signature_node;
  // Top-level `let` constants whose initializer is a simple integer
  // literal: name id -> value. Used by Var lowering to inline the
  // constant rather than emitting a load.
  std::unordered_map<uint32_t, int64_t> let_const_value;
  // Width annotation for the same constants when they were declared
  // with a `bits(N)` type. 0 means int (no specific width).
  std::unordered_map<uint32_t, uint32_t> let_const_width;
};

void type_check(const std::vector<File> &files, Arena &type_arena,
                Interner &interner, DiagEngine &diag,
                ElaboratedProgram *out);

// Look up a builtin (Phase 1: print_endline, etc.)
Type *make_builtin_print_endline(Arena &arena);

}  // namespace sail

#endif
