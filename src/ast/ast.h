#ifndef SAIL_AST_AST_H
#define SAIL_AST_AST_H

#include <cstdint>
#include <span>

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
enum class NExpKind : uint8_t {
  Const, Var, Add, Sub, Mul, Neg, Pow2, App, Times2,
};

struct NExp {
  NExpKind kind;
  SourceRange range;
  int64_t int_val = 0;
  Symbol name;            // Var, App
  NExp *l = nullptr;
  NExp *r = nullptr;
};

// ----------------------------------------------------------------------
// Type-level constraints: 'n >= 0, 'n + 'm == 64, 'n in {8,16,32,64}, ...
// ----------------------------------------------------------------------
enum class NCKind : uint8_t {
  True, False, Eq, Ne, Le, Lt, Ge, Gt, And, Or, Set, Not,
};

struct NConstraint {
  NCKind kind;
  SourceRange range;
  NExp *l = nullptr;
  NExp *r = nullptr;
  // For Set membership: l in {set[0], set[1], ...}
  int64_t *set_vals = nullptr;
  uint32_t n_set = 0;
  NConstraint *cl = nullptr;
  NConstraint *cr = nullptr;
};

// ----------------------------------------------------------------------
// Type expressions in source code (distinct from semantic Type).
// ----------------------------------------------------------------------
enum class TypeNodeKind : uint8_t {
  Unit, Bool, Int, String, Bits, Bit, Named, Tuple, Fn, App, Range,
  Set,        // {8, 16, 32, 64}
  IntLit,     // int(N)
  Vector, FVector, List, Atom, Real, Var, Implicit,
};

struct TypeNode {
  TypeNodeKind kind;
  SourceRange range;
  // Common payload
  Symbol name;                  // for Named, App, Var
  TypeNode *const *children = nullptr;  // for Tuple, App args, Fn params
  uint32_t n_children = 0;
  TypeNode *result = nullptr;   // Fn return
  // Bits/Vector: width nexp + literal width fast path
  NExp *width_nexp = nullptr;
  int64_t bits_width = 0;
  // Range payload
  NExp *range_lo = nullptr;
  NExp *range_hi = nullptr;
  // Set payload
  int64_t *set_vals = nullptr;
  uint32_t n_set = 0;
  // Vector element
  TypeNode *elem = nullptr;
  // For function types: associated effects (Phase 2 ignores).
};

// ----------------------------------------------------------------------
// Patterns
// ----------------------------------------------------------------------
enum class PatKind : uint8_t {
  Wildcard, Var, IntLit, StringLit, BoolLit, BitsLit, Tuple, Cons,
  Constructor,   // Foo(args) or Foo
  Struct,        // struct { f = pat, ... }
  As,            // pat as name
  Typed,         // (pat : ty)
  BitsConcat,    // p1 @ p2 @ ... @ pN on bits(N)
};

struct Pattern;
struct StructPatField {
  Symbol name;
  Pattern *pat;
};

struct Pattern {
  PatKind kind;
  SourceRange range;
  Symbol name;             // Var, Constructor name, BitsLit text, StringLit text, As name
  int64_t int_val = 0;     // IntLit
  bool bool_val = false;
  Pattern *const *children = nullptr;  // Tuple, Constructor args
  uint32_t n_children = 0;
  Pattern *inner = nullptr;  // As inner, Typed inner
  TypeNode *ty = nullptr;    // Typed
  StructPatField *fields = nullptr;   // Struct
  uint32_t n_fields = 0;
};

// ----------------------------------------------------------------------
// Expressions
// ----------------------------------------------------------------------
enum class ExprKind : uint8_t {
  IntLit,
  StringLit,
  BoolLit,
  BitsLit,
  UnitLit,
  Var,
  Call,            // f(args)
  Block,           // { e1; e2; ...; eN }
  Let,             // let x = e1 in e2
  If,              // if c then a else b
  Tuple,
  Assign,          // x = e
  Return,
  Throw,
  Try,
  Match,
  StructLit,       // struct { f = e, ... }
  StructUpdate,    // { e with f = v, ... }
  Field,           // e.f
  Index,           // e[i] or e[a..b]
  Cast,            // (e : ty)
  Foreach,
  While,
  Repeat,
  Vector,
  List,
  Cons,
  Ref,             // ref x
  Deref,           // *x
  Sizeof,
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
  int64_t int_val = 0;
  bool bool_val = false;
  Symbol name;              // Var, Call callee, Field name, BitsLit text, StringLit text
  Expr *const *children = nullptr;  // Call args, Block stmts, Tuple, Vector elems
  uint32_t n_children = 0;
  Expr *cond = nullptr;     // If cond, Foreach iter expr
  Expr *then_e = nullptr;   // If then
  Expr *else_e = nullptr;   // If else
  Pattern *pat = nullptr;   // Let pattern, Foreach var
  Expr *value = nullptr;    // Let bound value, Assign rhs, StructUpdate base
  Expr *body = nullptr;     // Let body, Match scrutinee, Foreach body
  TypeNode *ty = nullptr;   // Cast target
  StructFieldInit *fields = nullptr;
  uint32_t n_fields = 0;
  MatchArm *arms = nullptr;
  uint32_t n_arms = 0;
  // Index range
  Expr *idx_lo = nullptr;
  Expr *idx_hi = nullptr;
  // Foreach: induction variable name and lo/hi/step
  Symbol iter_name;
  Expr *iter_lo = nullptr;
  Expr *iter_hi = nullptr;
  Expr *iter_step = nullptr;
  bool iter_downto = false;
  // Filled in by sema:
  void *type = nullptr;
};

// ----------------------------------------------------------------------
// Top-level declarations
// ----------------------------------------------------------------------
enum class DeclKind : uint8_t {
  Default,         // default Order dec
  ValSpec,         // val foo : ty
  FunDef,          // function foo(args) = body
  Let,             // let x = e (top-level)
  TypeAlias,       // type X = T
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
  Infix,
  Constraint,
  Fixity,
  Operator,
};

struct Param {
  Symbol name;
  TypeNode *ty = nullptr;
  SourceRange range;
};

// Type scheme: forall (kinded vars). constraints. T
struct KindedVar {
  Symbol name;
  // 't (Type), 'n (Int), 'b (Bool) — Phase 2 we just track via tag.
  uint8_t kind = 0;  // 0=Type, 1=Int, 2=Bool, 3=Order
};

struct TypeScheme {
  KindedVar *quants = nullptr;
  uint32_t n_quants = 0;
  NConstraint *constr = nullptr;
  TypeNode *body = nullptr;
};

struct StructField {
  Symbol name;
  TypeNode *ty = nullptr;
};

struct EnumVariant {
  Symbol name;
};

struct UnionVariant {
  Symbol name;
  TypeNode *ty = nullptr;   // payload type or null for nullary
};

struct FunDef {
  Symbol name;
  Param *const *params = nullptr;
  uint32_t n_params = 0;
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
  SourceRange range;
  Symbol name;
  TypeNode *type = nullptr;     // ValSpec, Let with type, TypeAlias body
  TypeScheme *scheme = nullptr; // ValSpec with forall
  Expr *expr = nullptr;          // Let
  FunDef *fun = nullptr;         // FunDef
  StructField *fields = nullptr;
  uint32_t n_fields = 0;
  EnumVariant *enum_vars = nullptr;
  uint32_t n_enum_vars = 0;
  UnionVariant *union_vars = nullptr;
  uint32_t n_union_vars = 0;
  // Default order direction (true = dec)
  bool default_dec = true;
  // Pragma payload
  Symbol pragma_text;
  // Bitfield payload (DeclKind::Bitfield).
  // bf_width is the underlying bits(N) width.
  // bf_field_names / bf_field_hi / bf_field_lo are parallel arrays.
  uint32_t bf_width = 0;
  Symbol *bf_field_names = nullptr;
  int32_t *bf_field_hi = nullptr;
  int32_t *bf_field_lo = nullptr;
  uint32_t bf_n_fields = 0;
  // For `union clause name = Variant : ty`: the Decl looks like a
  // single-variant UnionDef, but sema appends the variant to an
  // existing UnionInfo rather than creating a fresh one.
  bool is_clause = false;
};

// ----------------------------------------------------------------------
// One parsed file
// ----------------------------------------------------------------------
struct File {
  uint32_t file_id = 0;
  Decl *const *decls = nullptr;
  uint32_t n_decls = 0;
};

}  // namespace sail

#endif
