#ifndef SAIL_AST_AST_H
#define SAIL_AST_AST_H

#include <cstdint>

#include "support/arena.h"
#include "support/intern.h"
#include "support/source_manager.h"

namespace sail {

// Forward decls
struct Expr;
struct TypeNode;
struct Pattern;
struct Decl;

// ----------------------------------------------------------------------
// Numeric type expressions: 'n + 'm, 8, 2 * 'k, etc.
// ----------------------------------------------------------------------
enum class NExpKind : u8 {
  Const,
  Var,
  Add,
  Sub,
  Mul,
  Neg,
  App,
};

struct NExp {
  NExpKind kind;
  __int128 int_val = 0;
  Symbol name; // Var, App
  NExp *l = nullptr;
  NExp *r = nullptr;
};

// ----------------------------------------------------------------------
// Type expressions in source code (distinct from semantic Type).
// ----------------------------------------------------------------------
enum class TypeNodeKind : u8 {
  Unit,
  Bool,
  Int,
  String,
  Bits,
  Bit,
  Named,
  Tuple,
  Fn,
  App,
  Range,
  Set,    // {8, 16, 32, 64}
  IntLit, // int(N)
  Vector,
  List,
  Atom,
  Real,
  Var,
  Implicit,
};

struct TypeNode {
  TypeNodeKind kind;
  SourceRange range;
  // Common payload
  Symbol name;                         // for Named, App, Var
  TypeNode *const *children = nullptr; // for Tuple, App args, Fn params
  u32 n_children = 0;
  TypeNode *result = nullptr; // Fn return
  // Bits/Vector: width nexp + literal width fast path
  NExp *width_nexp = nullptr;
  i64 bits_width = 0;
  // Set payload (TypeNodeKind::Set)
  i64 *set_vals = nullptr;
  u32 n_set = 0;
  // Vector element
  TypeNode *elem = nullptr;
  // For function types: associated effects (Phase 2 ignores).
};

// ----------------------------------------------------------------------
// Patterns
// ----------------------------------------------------------------------
enum class PatKind : u8 {
  Wildcard,
  Var,
  IntLit,
  StringLit,
  BoolLit,
  BitsLit,
  Tuple,
  Constructor, // Foo(args) or Foo
  Struct,      // struct { f = pat, ... }
  As,          // pat as name
  Typed,       // (pat : ty)
  BitsConcat,  // p1 @ p2 @ ... @ pN on bits(N)
  Or,          // p1 | p2 | ... | pN — alternatives in match arms
};

struct Pattern;
struct StructPatField {
  Symbol name;
  Pattern *pat;
};

struct Pattern {
  PatKind kind;
  SourceRange range;
  Symbol name; // Var, Constructor name, BitsLit text, StringLit text, As name
  __int128 int_val = 0; // IntLit
  bool bool_val = false;
  Pattern *const *children = nullptr; // Tuple, Constructor args
  u32 n_children = 0;
  Pattern *inner = nullptr;         // As inner, Typed inner
  TypeNode *ty = nullptr;           // Typed
  StructPatField *fields = nullptr; // Struct
  u32 n_fields = 0;
  // Legacy sema annotation slot. Semantic pattern types now live in
  // ElaboratedProgram::pattern_types; this field remains only as a
  // migration-time compatibility placeholder. Opaque void* keeps
  // ast.h free of a sema/type.h dependency.
  void *type = nullptr;
};

// ----------------------------------------------------------------------
// Expressions
// ----------------------------------------------------------------------
enum class ExprKind : u8 {
  IntLit,
  StringLit,
  BoolLit,
  BitsLit,
  UnitLit,
  Var,
  Call,  // f(args)
  Block, // { e1; e2; ...; eN }
  Let,   // let x = e1 in e2
  If,    // if c then a else b
  Tuple,
  Assign, // x = e
  Return,
  Throw,
  Try,
  Match,
  StructLit,    // struct { f = e, ... }
  StructUpdate, // { e with f = v, ... }
  Field,        // e.f
  Index,        // e[i] or e[a..b]
  Cast,         // (e : ty)
  Foreach,
  While,
  Repeat,
  Vector,
};

struct StructFieldInit {
  Symbol name;
  Expr *value;
};

struct MatchArm {
  Pattern *pat = nullptr;
  Expr *guard = nullptr;
  Expr *body = nullptr;
};

struct Expr {
  ExprKind kind;
  SourceRange range;
  // Common payload (union-ish, used by kind):
  __int128 int_val = 0;
  bool bool_val = false;
  Symbol name; // Var, Call callee, Field name, BitsLit text, StringLit text
  Expr *const *children =
      nullptr; // Call args, Block stmts, Tuple, Vector elems
  u32 n_children = 0;
  Expr *cond = nullptr;   // If cond, Foreach iter expr
  Expr *then_e = nullptr; // If then
  Expr *else_e = nullptr; // If else
  Pattern *pat = nullptr; // Let pattern, Foreach var
  Expr *value = nullptr;  // Let bound value, Assign rhs, StructUpdate base
  Expr *body = nullptr;   // Let body, Match scrutinee, Foreach body
  TypeNode *ty = nullptr; // Cast target
  StructFieldInit *fields = nullptr;
  u32 n_fields = 0;
  MatchArm *arms = nullptr;
  u32 n_arms = 0;
  // Index range
  Expr *idx_lo = nullptr;
  Expr *idx_hi = nullptr;
  // Foreach: induction variable name and lo/hi/step
  Symbol iter_name;
  Expr *iter_lo = nullptr;
  Expr *iter_hi = nullptr;
  Expr *iter_step = nullptr;
  bool iter_downto = false;
  // Legacy sema annotation slot. Semantic expression types now live in
  // ElaboratedProgram::expr_types; this field remains only as a
  // migration-time compatibility placeholder.
  void *type = nullptr;
};

// ----------------------------------------------------------------------
// Top-level declarations
// ----------------------------------------------------------------------
enum class DeclKind : u8 {
  Default,   // default Order dec
  ValSpec,   // val foo : ty
  FunDef,    // function foo(args) = body
  Let,       // let x = e (top-level)
  TypeAlias, // type X = T
  StructDef,
  UnionDef,
  EnumDef,
  RegisterDef,
  Pragma,
  Include,
  Scattered,
  Clause,
  Mapping,
  Bitfield,
  Overload,
  Constraint,
  Fixity,
};

struct Param {
  Symbol name;
  TypeNode *ty = nullptr;
  SourceLoc loc;
};

struct StructField {
  Symbol name;
  TypeNode *ty = nullptr;
};

struct UnionVariant {
  Symbol name;
  TypeNode *ty = nullptr; // payload type or null for nullary
};

struct FunDef {
  Symbol name;
  Param *const *params = nullptr;
  u32 n_params = 0;
  TypeNode *return_ty = nullptr;
  Expr *body = nullptr;
  // For `function clause f(pat1, pat2, ...) = body`: the parallel
  // list of argument patterns. sema merges all clauses with the same
  // name into one function whose body is a match over these patterns.
  // Null when not a clause. For single-arg clauses this is the raw
  // pattern; for multi-arg it's a PatKind::Tuple over the arguments.
  Pattern *param_pat = nullptr;
  // Optional `if <expr>` guard between the parameter list and the
  // body for `function clause f(pat) if guard = body`. Threaded by
  // sema's merge pass into the synthetic match arm's guard slot.
  Expr *clause_guard = nullptr;
  // Set by the parser when the source used `function clause ...`.
  bool is_clause = false;
};

struct Decl {
  DeclKind kind;
  // Source location of the keyword that introduced the decl (e.g. the
  // `function`, `val`, `struct`, ... token). Used by sema to attach
  // diagnostics to top-level definitions. Stamped by the parser at the
  // start of each parse_* entry; default-zero for synthetic decls.
  SourceLoc loc;
  Symbol name;
  TypeNode *type = nullptr; // ValSpec, Let with type, TypeAlias body
  Expr *expr = nullptr;     // Let
  FunDef *fun = nullptr;    // FunDef
  StructField *fields = nullptr;
  u32 n_fields = 0;
  Symbol *enum_vars = nullptr;
  u32 n_enum_vars = 0;
  UnionVariant *union_vars = nullptr;
  u32 n_union_vars = 0;
  // Bitfield payload (DeclKind::Bitfield).
  // bf_width is the underlying bits(N) width.
  // bf_field_names / bf_field_hi / bf_field_lo are parallel arrays.
  // bf_field_hi_ref / bf_field_lo_ref carry an identifier that sema
  // should fold through its type-alias map. A zero-id entry means
  // the parser already stored a literal integer in bf_field_hi/lo.
  u32 bf_width = 0;
  Symbol *bf_field_names = nullptr;
  i32 *bf_field_hi = nullptr;
  i32 *bf_field_lo = nullptr;
  Symbol *bf_field_hi_ref = nullptr;
  Symbol *bf_field_lo_ref = nullptr;
  u32 bf_n_fields = 0;
  // For `union clause name = Variant : ty`: the Decl looks like a
  // single-variant UnionDef, but sema appends the variant to an
  // existing UnionInfo rather than creating a fresh one.
  bool is_clause = false;
  bool is_newtype = false; // from `newtype X = Ctor : T`
  // Set when the decl originated from a `<->` mapping form — either
  // `val name : A <-> B` or `mapping name : A <-> B = { ... }`. sema
  // uses this to let call-sites call the mapping in either direction
  // without flagging a type mismatch, even when no backwards FunDef
  // could be synthesised from the clauses.
  bool is_mapping_forwards = false;
  // Typevar Set constraints from `forall 'tv, 'tv in {v1, v2, ...}`.
  // Parallel arrays: tv_set_names[i] / tv_set_vals starting at
  // tv_set_offsets[i] with tv_set_counts[i] elements.
  // Only populated for ValSpec decls.
  Symbol *tv_set_names = nullptr;
  u32 *tv_set_offsets = nullptr;
  u32 *tv_set_counts = nullptr;
  i64 *tv_set_vals = nullptr;
  u32 n_tv_sets = 0;
  // Type-parameter names for TypeAlias decls (e.g. `type MyResult('a, 'b)
  // = result('a, 'b)`). Used by lower_type_node to substitute App
  // arguments into the alias body. Empty for non-parameterised aliases.
  Symbol *type_params = nullptr;
  u32 n_type_params = 0;
};

// ----------------------------------------------------------------------
// One parsed file
// ----------------------------------------------------------------------
struct File {
  u32 file_id = 0;
  Decl *const *decls = nullptr;
  u32 n_decls = 0;
};

} // namespace sail

#endif
