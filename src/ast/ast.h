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
// Type expressions in source code (distinct from semantic Type).
// Phase 1 supports only the few we need; extended in Phase 2.
// ----------------------------------------------------------------------
enum class TypeNodeKind : uint8_t {
  Unit, Bool, Int, String, Bits, Named, Tuple, Fn,
};

struct TypeNode {
  TypeNodeKind kind;
  SourceRange range;
  // Payload — minimal for Phase 1.
  Symbol name;                  // for Named
  TypeNode *const *children;    // for Tuple/Fn (params), Bits (width — degenerate)
  uint32_t n_children = 0;
  TypeNode *result = nullptr;   // Fn return
  // For Bits/Vector: a literal width if known.
  int64_t bits_width = 0;
};

// ----------------------------------------------------------------------
// Patterns
// ----------------------------------------------------------------------
enum class PatKind : uint8_t {
  Wildcard, Var, IntLit, StringLit, BoolLit, Tuple,
};

struct Pattern {
  PatKind kind;
  SourceRange range;
  Symbol name;             // Var
  int64_t int_val = 0;     // IntLit
  bool bool_val = false;
  Symbol str_val;          // StringLit
  Pattern *const *children = nullptr;  // Tuple
  uint32_t n_children = 0;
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
  Match,
  // Binary/unary forms collapsed into Call with operator name as callee.
};

struct Expr {
  ExprKind kind;
  SourceRange range;
  // Common payload (union-ish, used by kind):
  int64_t int_val = 0;
  bool bool_val = false;
  Symbol name;              // Var, Call (callee), Let var, BitsLit text, StringLit text
  Expr *const *children = nullptr;  // Call args, Block stmts, Tuple, etc.
  uint32_t n_children = 0;
  Expr *cond = nullptr;     // If cond
  Expr *then_e = nullptr;   // If then
  Expr *else_e = nullptr;   // If else
  Pattern *pat = nullptr;   // Let pattern
  Expr *value = nullptr;    // Let bound value, Assign rhs
  Expr *body = nullptr;     // Let body, Match scrutinee
  // Filled in by sema:
  // (semantic Type* — defined in sema/type.h, kept opaque here)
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
  TypeDef,
  StructDef,
  UnionDef,
  EnumDef,
  RegisterDef,
  Pragma,
  // Phase 2+:
  Scattered, Clause, Mapping, Bitfield, Overload, Infix, Constraint,
};

struct Param {
  Symbol name;
  TypeNode *ty = nullptr;
  SourceRange range;
};

struct FunDef {
  Symbol name;
  Param *const *params = nullptr;
  uint32_t n_params = 0;
  TypeNode *return_ty = nullptr;
  Expr *body = nullptr;
};

struct Decl {
  DeclKind kind;
  SourceRange range;
  Symbol name;
  TypeNode *type = nullptr;     // ValSpec
  Expr *expr = nullptr;          // Let
  FunDef *fun = nullptr;         // FunDef
  // Default order direction (true = dec)
  bool default_dec = true;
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
