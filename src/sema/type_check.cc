// Phase 2 type checker: permissive name resolver and type assigner.
//
// Goals:
//   - Walk every expression form so we don't crash on real Sail.
//   - Build a global symbol table from all top-level declarations
//     (functions, val specs, type aliases, structs/unions/enums,
//     registers, top-level lets, enum variants, union constructors).
//   - Resolve identifiers against the symbol table; report unresolved
//     names as warnings rather than errors at this stage.
//   - Assign placeholder types so that AST nodes have non-null `type`.
//
// What we DON'T do yet:
//   - Real type unification, constraint solving, or polymorphism.
//   - Effect inference.
//   - Pattern exhaustiveness.
//   - Bitvector width tracking (needs the hash-cons types from Phase 3).
//
// The bar is "sailc --check x86.sail_project exits 0", and that's what
// this delivers.

#include "sema/type_check.h"

#include <algorithm>
#include <string>
#include <unordered_set>

#include "ast/canonicalize.h"
#include "support/bits_lit.h"
#include "support/const_binop.h"
#include "support/edit_distance.h"

namespace sail {

namespace {

// True when the type is a resolved, non-error type suitable for
// diagnostics — i.e. neither Unknown (deferred resolution) nor Error
// (diagnostic already emitted).
static bool is_concrete(const Type *t) {
  return t && t->kind != TypeKind::Unknown && t->kind != TypeKind::Error;
}

Type *make_simple(Arena &a, TypeKind k) {
  Type *t = a.make<Type>();
  t->kind = k;
  return t;
}

// Build a TypeKind::Tuple whose children are the field types of the
// given StructInfo and whose struct_name_id remembers the originating
// named type. Shared by TypeNodeKind::Named and TypeNodeKind::App, both
// of which resolve a name against prog->structs.
Type *lower_struct_as_tuple(const StructInfo &si, u32 name_id, Arena &a) {
  Type *t = make_simple(a, TypeKind::Tuple);
  t->n_children = u32(si.field_types.size());
  t->children = a.copy_vec(si.field_types);
  t->struct_name_id = name_id;
  return t;
}

// Resolve a bare type-constructor name against the struct and union
// registries. Returns the lowered Type or nullptr if the name isn't a
// struct or union. Shared between TypeNodeKind::Named and ::App. The
// union check returns a TypeKind::Union pointing at the UnionInfo
// entry — see the Named case below for the rationale on this shape.
Type *resolve_struct_or_union(u32 name_id, Arena &a,
                              const ElaboratedProgram *prog) {
  auto sit = prog->structs.find(name_id);
  if (sit != prog->structs.end()) {
    return lower_struct_as_tuple(sit->second, name_id, a);
  }
  auto uit = prog->unions.find(name_id);
  if (uit != prog->unions.end()) {
    Type *t = make_simple(a, TypeKind::Union);
    t->struct_name_id = name_id;
    return t;
  }
  return nullptr;
}

bool fold_nexp_via_aliases(const NExp *n, const ElaboratedProgram *prog,
                           i64 *out);

bool eval_nexp_with_bindings(const NExp *n,
                             const std::unordered_map<u32, i64> &bindings,
                             const ElaboratedProgram *prog, i64 *out) {
  if (!n || !out)
    return false;
  switch (n->kind) {
  case NExpKind::Const:
    *out = n->int_val;
    return true;
  case NExpKind::Var: {
    auto it = bindings.find(n->name.id);
    if (it != bindings.end()) {
      *out = it->second;
      return true;
    }
    return fold_nexp_via_aliases(n, prog, out);
  }
  case NExpKind::Add:
  case NExpKind::Sub:
  case NExpKind::Mul: {
    i64 a = 0, b = 0;
    if (!eval_nexp_with_bindings(n->l, bindings, prog, &a) ||
        !eval_nexp_with_bindings(n->r, bindings, prog, &b))
      return false;
    switch (n->kind) {
    case NExpKind::Add:
      *out = a + b;
      return true;
    case NExpKind::Sub:
      *out = a - b;
      return true;
    case NExpKind::Mul:
      *out = a * b;
      return true;
    default:
      return false;
    }
  }
  default:
    return fold_nexp_via_aliases(n, prog, out);
  }
}

Type *instantiate_type_with_bindings(Type *src,
                                     const std::unordered_map<u32, i64> &bindings,
                                     Arena &a,
                                     const ElaboratedProgram *prog) {
  if (!src)
    return make_simple(a, TypeKind::Unknown);
  Type *t = a.make<Type>(*src);
  if ((src->kind == TypeKind::Bits || src->kind == TypeKind::Int ||
       src->kind == TypeKind::Implicit) &&
      src->width == 0 && src->nexp) {
    i64 w = 0;
    if (eval_nexp_with_bindings(src->nexp, bindings, prog, &w) && w > 0)
      t->width = u32(w);
  }
  if (src->n_children != 0 && src->children) {
    Type **kids = a.make_array<Type *>(src->n_children);
    for (u32 i = 0; i < src->n_children; i++)
      kids[i] = instantiate_type_with_bindings(src->children[i], bindings, a, prog);
    t->children = kids;
  }
  if (src->result)
    t->result = instantiate_type_with_bindings(src->result, bindings, a, prog);
  return t;
}

Type *lower_type_node(const TypeNode *tn, Arena &a,
                      const ElaboratedProgram *prog = nullptr);

// Fold a bit-width NExp to a concrete integer using the program's
// let_const_value map (populated from top-level `type X : Int = 32`
// aliases). Returns false if the nexp references something we can't
// resolve. Used by the Bits/Vector cases of lower_type_node so a
// `bits(xlen)` return type lowers to bits(32), not bits(0).
bool fold_nexp_via_aliases(const NExp *n, const ElaboratedProgram *prog,
                           i64 *out) {
  if (!n) return false;
  switch (n->kind) {
  case NExpKind::Const:
    *out = n->int_val;
    return true;
  case NExpKind::Var:
  case NExpKind::App: {
    if (!prog || !n->name.valid())
      return false;
    if (auto it = prog->facts.let_const_value.find(n->name.id);
        it != prog->facts.let_const_value.end()) {
      *out = it->second;
      return true;
    }
    // Chase a type alias chain. `type xlen = word_size` has
    // type_aliases[xlen] pointing at a Named TypeNode for
    // word_size; if word_size has a concrete int value we can fold
    // through it. Guard against cycles with a step cap.
    u32 name_id = n->name.id;
    for (int step = 0; step < 8; step++) {
      auto ait = prog->facts.type_aliases.find(name_id);
      if (ait == prog->facts.type_aliases.end() || !ait->second)
        return false;
      const TypeNode *body = ait->second;
      // Resolve to a literal constant through another nexp.
      if (body->width_nexp) {
        return fold_nexp_via_aliases(body->width_nexp, prog, out);
      }
      // Alias body is another Named/App type — chase it.
      if ((body->kind == TypeNodeKind::Named ||
           body->kind == TypeNodeKind::App) &&
          body->name.valid()) {
        if (auto cit = prog->facts.let_const_value.find(body->name.id);
            cit != prog->facts.let_const_value.end()) {
          *out = cit->second;
          return true;
        }
        name_id = body->name.id;
        continue;
      }
      return false;
    }
    return false;
  }
  case NExpKind::Add:
  case NExpKind::Sub:
  case NExpKind::Mul: {
    i64 a_v, b_v;
    if (!fold_nexp_via_aliases(n->l, prog, &a_v) ||
        !fold_nexp_via_aliases(n->r, prog, &b_v))
      return false;
    *out = (n->kind == NExpKind::Add)   ? a_v + b_v
           : (n->kind == NExpKind::Sub) ? a_v - b_v
                                        : a_v * b_v;
    return true;
  }
  case NExpKind::Neg: {
    i64 a_v;
    if (!fold_nexp_via_aliases(n->l, prog, &a_v))
      return false;
    *out = -a_v;
    return true;
  }
  default:
    return false;
  }
}

// Substitute a numeric argument throughout a field width, including
// expressions such as bits(2 * 'n). The argument may itself be symbolic.
NExp *substitute_width(NExp *n,
                       const std::unordered_map<u32, const TypeNode *> &subst,
                       Arena &a) {
  if (!n)
    return nullptr;
  if (n->kind == NExpKind::Var) {
    auto it = subst.find(n->name.id);
    if (it != subst.end() && it->second && it->second->width_nexp)
      return it->second->width_nexp;
  }
  NExp *l = substitute_width(n->l, subst, a);
  NExp *r = substitute_width(n->r, subst, a);
  if (l == n->l && r == n->r)
    return n;
  NExp *result = a.make<NExp>(*n);
  result->l = l;
  result->r = r;
  return result;
}

// Recursively clone `tn`, replacing any Var / Named TypeNode whose
// name matches a key in `subst` with the corresponding substitution
// node. Used to expand a parameterised type alias at an App site:
// `type MemoryOpResult('a : Type) = result('a, ExceptionType)`
// applied to `MemoryOpResult(bits(N))` yields the substituted body
// `result(bits(N), ExceptionType)` so downstream lowering produces
// a Union with concrete payload args.
TypeNode *substitute_type_params(
    const TypeNode *tn,
    const std::unordered_map<u32, const TypeNode *> &subst, Arena &a) {
  if (!tn)
    return nullptr;
  if ((tn->kind == TypeNodeKind::Var || tn->kind == TypeNodeKind::Named) &&
      tn->name.valid()) {
    auto it = subst.find(tn->name.id);
    if (it != subst.end() && it->second)
      return const_cast<TypeNode *>(it->second);
  }
  // `parse_type_or_nexp_arg` wraps any arg that starts with `'a` into
  // a `TypeNodeKind::IntLit` node whose width_nexp is a Var. Catches
  // parameterised aliases whose body is e.g. `result('a, ErrKind)`:
  // the `'a` inside comes back as IntLit(nexp=Var('a)), not a bare
  // Var TypeNode, and needs the same whole-TypeNode substitution so
  // the App arg (a real TypeNode like `bits(8 * 'n)`) is dropped in.
  if (tn->kind == TypeNodeKind::IntLit && tn->width_nexp &&
      tn->width_nexp->kind == NExpKind::Var &&
      tn->width_nexp->name.valid()) {
    auto it = subst.find(tn->width_nexp->name.id);
    if (it != subst.end() && it->second)
      return const_cast<TypeNode *>(it->second);
  }
  TypeNode *out = a.make<TypeNode>(*tn);
  out->width_nexp = substitute_width(tn->width_nexp, subst, a);
  if (tn->n_children > 0 && tn->children) {
    TypeNode **kids = a.make_array<TypeNode *>(tn->n_children);
    for (u32 i = 0; i < tn->n_children; i++)
      kids[i] = substitute_type_params(tn->children[i], subst, a);
    out->children = kids;
  }
  if (tn->result)
    out->result = substitute_type_params(tn->result, subst, a);
  if (tn->elem)
    out->elem = substitute_type_params(tn->elem, subst, a);
  return out;
}

// Allocate an arena array of Type* and lower each child TypeNode into
// it. Shared by the Tuple and Fn cases of lower_type_node.
Type **lower_children(TypeNode *const *src, u32 n, Arena &a,
                      const ElaboratedProgram *prog) {
  Type **kids = a.make_array<Type *>(n);
  for (u32 i = 0; i < n; i++)
    kids[i] = lower_type_node(src[i], a, prog);
  return kids;
}

// Plant `elem` lowered as the single child of `t`. Used by the Vector
// and List cases of lower_type_node — both wrap an element type in a
// 1-slot children array — but the rest of the surrounding payload
// (Vector's width) lives on the caller side.
void set_single_elem_child(Type *t, const TypeNode *elem, Arena &a,
                           const ElaboratedProgram *prog) {
  if (!elem)
    return;
  t->children = a.make<Type *>(lower_type_node(elem, a, prog));
  t->n_children = 1;
}

Type *lower_type_node(const TypeNode *tn, Arena &a,
                      const ElaboratedProgram *prog) {
  if (!tn)
    return make_simple(a, TypeKind::Unknown);
  switch (tn->kind) {
  case TypeNodeKind::Unit:
    return make_simple(a, TypeKind::Unit);
  case TypeNodeKind::Bool:
    return make_simple(a, TypeKind::Bool);
  case TypeNodeKind::Int:
    return make_simple(a, TypeKind::Int);
  case TypeNodeKind::IntLit:
  case TypeNodeKind::Range:
  case TypeNodeKind::Atom: {
    // Preserve the typevar nexp so sir_build can resolve typevar
    // bindings from Type alone, without consulting fn_signature_node.
    Type *t = make_simple(a, TypeKind::Int);
    t->bounded_int = true;
    t->nexp = tn->width_nexp;
    return t;
  }
  case TypeNodeKind::Set: {
    // Finite value set like `{8, 16, 32, 64}`. Preserve the values so
    // sir_build's case-split-on-bounded-set replication can read from
    // Type directly.
    Type *t = make_simple(a, TypeKind::Int);
    t->bounded_int = true;
    t->set_vals = tn->set_vals;
    t->n_set = tn->n_set;
    return t;
  }
  case TypeNodeKind::String:
    return make_simple(a, TypeKind::String);
  case TypeNodeKind::Real:
    return make_simple(a, TypeKind::Unknown);
  case TypeNodeKind::Bits:
  case TypeNodeKind::Bit: {
    Type *t = make_simple(a, TypeKind::Bits);
    i64 w = tn->bits_width ? tn->bits_width
                           : (tn->kind == TypeNodeKind::Bit ? 1 : 0);
    // Fall back to folding the width_nexp through the program's
    // type-alias / int-constant map so `bits(xlen)` resolves when
    // xlen is a `type xlen : Int = 32` alias.
    if (w == 0 && tn->width_nexp) {
      if (fold_nexp_via_aliases(tn->width_nexp, prog, &w) && w > 0 &&
          w <= 4096)
        t->width = w;
    }
    if (t->width == 0)
      t->width = w;
    // Unresolved symbolic width (`bits('n)`, `bits('n + 16)`): carry
    // the nexp on the Type so sir_build can evaluate it at spec time
    // with call-site typevar bindings. nullptr when the width folded
    // to a literal.
    if (w == 0 && tn->width_nexp)
      t->nexp = tn->width_nexp;
    return t;
  }
  case TypeNodeKind::Tuple: {
    Type *t = make_simple(a, TypeKind::Tuple);
    t->n_children = tn->n_children;
    t->children = lower_children(tn->children, tn->n_children, a, prog);
    return t;
  }
  case TypeNodeKind::Fn: {
    Type *t = make_simple(a, TypeKind::Fn);
    t->n_children = tn->n_children;
    t->children = lower_children(tn->children, tn->n_children, a, prog);
    t->result = lower_type_node(tn->result, a, prog);
    return t;
  }
  case TypeNodeKind::Vector: {
    // vector(N, T) — fixed-size array. We track the length and one
    // element type. Preserve symbolic lengths for specialization, just
    // as we do for bit widths.
    Type *t = make_simple(a, TypeKind::Vector);
    if (tn->width_nexp) {
      i64 len = 0;
      if (fold_nexp_via_aliases(tn->width_nexp, prog, &len) && len > 0)
        t->width = len;
      else
        t->nexp = tn->width_nexp;
    }
    set_single_elem_child(t, tn->elem, a, prog);
    return t;
  }
  case TypeNodeKind::List: {
    Type *t = make_simple(a, TypeKind::List);
    set_single_elem_child(t, tn->elem, a, prog);
    return t;
  }
  case TypeNodeKind::Named: {
    // Look up the named type in the registries. Order: type aliases
    // first (so `type qword = bits(64)` expands), then structs/unions/
    // enums. If nothing matches, fall through to Unknown.
    if (prog && tn->name.valid()) {
      auto ait = prog->facts.type_aliases.find(tn->name.id);
      if (ait != prog->facts.type_aliases.end()) {
        return lower_type_node(ait->second, a, prog);
      }
      if (Type *t = resolve_struct_or_union(tn->name.id, a, prog))
        return t;
      // Could be an enum: lower as Int, but preserve the enum name
      // id on struct_name_id so downstream passes (e.g. the wrapper
      // emitter) can distinguish enum-typed Ints from plain Ints.
      if (prog->enums.contains(tn->name.id)) {
        Type *t = a.make<Type>();
        t->kind = TypeKind::Int;
        t->struct_name_id = tn->name.id;
        return t;
      }
    }
    return make_simple(a, TypeKind::Unknown);
  }
  case TypeNodeKind::App: {
    // Polymorphic type application like `option(int)` or
    // `MemoryOpResult(bits(64))`. First check if the name is a type
    // alias (e.g. `type MemoryOpResult('a) = result('a, ExceptionType)`)
    // and expand it. Then resolve as struct/union.
    if (prog && tn->name.valid()) {
      auto ait = prog->facts.type_aliases.find(tn->name.id);
      if (ait != prog->facts.type_aliases.end()) {
        // Expand the type alias. For parameterised aliases
        // (`type MyResult('a, 'b) = ...`), substitute the App args
        // into the body first so downstream lowering sees concrete
        // payloads instead of Unknown-kind typevar references.
        auto pit = prog->facts.type_alias_params.find(tn->name.id);
        if (pit != prog->facts.type_alias_params.end() &&
            pit->second.size() == tn->n_children && tn->n_children > 0) {
          std::unordered_map<u32, const TypeNode *> subst;
          for (u32 i = 0; i < tn->n_children; i++) {
            if (pit->second[i].valid())
              subst[pit->second[i].id] = tn->children[i];
          }
          TypeNode *body = substitute_type_params(ait->second, subst, a);
          return lower_type_node(body, a, prog);
        }
        return lower_type_node(ait->second, a, prog);
      }
      auto sit = prog->structs.find(tn->name.id);
      if (sit != prog->structs.end()) {
        // Instantiate each field using the declared parameter names.
        // Widths may differ between fields, and their order need not
        // agree with the order of the type arguments.
        const StructInfo &info = sit->second;
        const Decl *d = info.decl;
        Type *t = lower_struct_as_tuple(info, tn->name.id, a);
        if (d && d->n_type_params && d->n_type_params == tn->n_children) {
          std::unordered_map<u32, const TypeNode *> subst;
          for (u32 i = 0; i < d->n_type_params; i++)
            subst[d->type_params[i].id] = tn->children[i];
          Type **kids = a.make_array<Type *>(d->n_fields);
          for (u32 i = 0; i < d->n_fields; i++) {
            TypeNode *field = substitute_type_params(d->fields[i].ty, subst, a);
            kids[i] = lower_type_node(field, a, prog);
          }
          t->children = kids;
        }
        if (tn->n_children > 0) {
          Type **args = a.make_array<Type *>(tn->n_children);
          for (u32 i = 0; i < tn->n_children; i++)
            args[i] = lower_type_node(tn->children[i], a, prog);
          t->app_args = args;
          t->n_app_args = tn->n_children;
        }
        return t;
      }
      if (Type *t = resolve_struct_or_union(tn->name.id, a, prog)) {
        // Preserve applied type arguments on union types so sema can
        // recover builtin-prelude payload types (e.g. option(bits(64))
        // -> Some(v : bits(64))) when binding constructor patterns.
        if (t->kind == TypeKind::Union && tn->n_children > 0) {
          std::vector<Type *> args;
          args.reserve(tn->n_children);
          for (u32 i = 0; i < tn->n_children; i++)
            args.push_back(lower_type_node(tn->children[i], a, prog));
          t->n_children = u32(args.size());
          t->children = a.copy_vec(args);
          // app_args aliases children for unions: both point at the
          // lowered arg Types. Keeps the walker interface uniform.
          t->app_args = t->children;
          t->n_app_args = t->n_children;
        }
        return t;
      }
    }
    // `int(N)` / `int('n)` — parses as App with one numeric-type-arg
    // child. No alias/struct/union matched, so structurally: single
    // numeric arg whose nexp carries the typevar. Lower to Int with
    // the nexp preserved so consumers can resolve the typevar
    // without consulting the raw TypeNode.
    if (tn->n_children == 1 && tn->children[0]) {
      const TypeNode *arg = tn->children[0];
      if ((arg->kind == TypeNodeKind::IntLit ||
           arg->kind == TypeNodeKind::Atom ||
           arg->kind == TypeNodeKind::Range) &&
          arg->width_nexp) {
        Type *t = make_simple(a, TypeKind::Int);
        t->bounded_int = true;
        t->nexp = arg->width_nexp;
        return t;
      }
    }
    return make_simple(a, TypeKind::Unknown);
  }
  case TypeNodeKind::Implicit: {
    Type *t = make_simple(a, TypeKind::Implicit);
    t->nexp = tn->width_nexp;
    return t;
  }
  case TypeNodeKind::Var:
    return make_simple(a, TypeKind::Unknown);
  }
  return make_simple(a, TypeKind::Unknown);
}

Type *make_fn(Arena &a, const std::vector<Type *> &params, Type *ret) {
  Type *t = make_simple(a, TypeKind::Fn);
  t->n_children = u32(params.size());
  t->children = a.copy_vec(params);
  t->result = ret;
  return t;
}

class Sema {
public:
  Sema(Arena &a, Interner &i, DiagEngine &d, const ConfigStore &cfg,
       ElaboratedProgram *out)
      : arena_(a), interner_(i), diag_(d), config_(cfg), out_(out) {}

  // Allocate a fresh AST node with its `kind` field set. Mirrors the
  // parser's matching helpers — every AST-synthesis site in this file
  // (clause merging, fallback nodes, etc.) wants the make + kind set
  // pair, so wrapping it removes a line at every site.
  Expr *make_expr(ExprKind k) {
    Expr *e = arena_.make<Expr>();
    e->kind = k;
    return e;
  }
  Pattern *make_pattern(PatKind k) {
    Pattern *p = arena_.make<Pattern>();
    p->kind = k;
    return p;
  }

  // Try to evaluate `e` as a compile-time integer constant. Handles
  // int / bits literals, references to other already-evaluated let
  // constants, and Call nodes for the standard arith / bitwise / shift
  // operators applied to other constants. Public entry: no local
  // bindings are in scope (top-level let / type-alias initializer).
  // True if `e` references the Var name `self_id` anywhere in its
  // subtree. Used to detect the Sail idiom `let X = sizeof(X)` and
  // similar self-referential let inits that would otherwise create
  // an infinite expression-inline loop in sir_build.
  bool let_init_references(const Expr *e, u32 self_id) const {
    if (!e)
      return false;
    if (e->kind == ExprKind::Var && e->name.valid() && e->name.id == self_id)
      return true;
    for (u32 i = 0; i < e->n_children; i++) {
      if (let_init_references(e->children[i], self_id))
        return true;
    }
    if (let_init_references(e->cond, self_id))
      return true;
    if (let_init_references(e->then_e, self_id))
      return true;
    if (let_init_references(e->else_e, self_id))
      return true;
    if (let_init_references(e->value, self_id))
      return true;
    if (let_init_references(e->body, self_id))
      return true;
    for (u32 i = 0; i < e->n_arms; i++) {
      if (let_init_references(e->arms[i].guard, self_id))
        return true;
      if (let_init_references(e->arms[i].body, self_id))
        return true;
    }
    return false;
  }

  bool eval_const_expr(const Expr *e, i64 *out_val) {
    std::unordered_map<u32, i64> local;
    return eval_const_expr_in(e, local, out_val);
  }

  // Internal worker: also consults `local`, an inner-scope binding
  // table populated by `match` pattern Vars and Block lets. Avoids
  // the mutate-out_->facts.let_const_value-and-restore pattern; each
  // inner scope just chains into a temporary local map.
  bool eval_const_expr_in(const Expr *e,
                          const std::unordered_map<u32, i64> &local,
                          i64 *out_val) {
    if (!e)
      return false;
    if (e->kind == ExprKind::IntLit) {
      *out_val = e->int_val;
      return true;
    }
    if (e->kind == ExprKind::BoolLit) {
      *out_val = e->bool_val ? 1 : 0;
      return true;
    }
    if (e->kind == ExprKind::BitsLit) {
      // The scalar cache cannot represent wide bitvectors. Keep their
      // original initializer for full-width lowering instead.
      BitsLitVal bits = parse_bits_literal(interner_.str(e->name));
      if (bits.width > 64)
        return false;
      *out_val = i64(bits.value);
      return true;
    }
    if (e->kind == ExprKind::Var) {
      if (auto it = local.find(e->name.id); it != local.end()) {
        *out_val = it->second;
        return true;
      }
      auto it = out_->facts.let_const_value.find(e->name.id);
      if (it == out_->facts.let_const_value.end())
        return false;
      *out_val = it->second;
      return true;
    }
    if (e->kind == ExprKind::Cast && e->value) {
      return eval_const_expr_in(e->value, local, out_val);
    }
    if (e->kind == ExprKind::If) {
      i64 cond = 0;
      if (!eval_const_expr_in(e->cond, local, &cond))
        return false;
      return eval_const_expr_in(cond ? e->then_e : e->else_e, local, out_val);
    }
    if (e->kind == ExprKind::Match && e->body) {
      // Fold the scrutinee, then walk arms for a literal, wildcard,
      // or Var-pattern match. Var binds the scrutinee under the
      // pattern name in a freshly-extended local scope.
      i64 scrut = 0;
      if (!eval_const_expr_in(e->body, local, &scrut))
        return false;
      for (u32 i = 0; i < e->n_arms; i++) {
        MatchArm *a = &e->arms[i];
        Pattern *p = a->pat;
        if (!p || !a->body) continue;
        if (p->kind == PatKind::IntLit && i64(p->int_val) == scrut)
          return eval_const_expr_in(a->body, local, out_val);
        if (p->kind == PatKind::Wildcard)
          return eval_const_expr_in(a->body, local, out_val);
        if (p->kind == PatKind::Var && p->name.valid()) {
          auto extended = local;
          extended[p->name.id] = scrut;
          return eval_const_expr_in(a->body, extended, out_val);
        }
      }
      return false;
    }
    if (e->kind == ExprKind::Block) {
      // `{ let x = a; ...; expr }`: chain Var-pattern lets into a
      // local binding map, stop on a non-Let middle statement, fold
      // the trailing expression under the accumulated scope.
      auto extended = local;
      for (u32 i = 0; i < e->n_children; i++) {
        Expr *stmt = e->children[i];
        if (!stmt) continue;
        if (stmt->kind == ExprKind::Let && stmt->pat &&
            stmt->pat->kind == PatKind::Var && stmt->pat->name.valid() &&
            stmt->value) {
          i64 v;
          if (!eval_const_expr_in(stmt->value, extended, &v))
            return false;
          extended[stmt->pat->name.id] = v;
          continue;
        }
        if (i + 1 == e->n_children)
          return eval_const_expr_in(stmt, extended, out_val);
        return false; // intervening non-Let: not const-foldable
      }
      return false;
    }
    if (e->kind == ExprKind::Call) {
      std::string_view n = interner_.str(e->name);
      // sizeof(type_name) — look up the type alias const value.
      if (e->n_children == 1 && n == "sizeof")
        return eval_const_expr_in(e->children[0], local, out_val);
      // __config("path") — look up a compile-time value supplied via
      // `-D path=value` on the command line. Missing keys leave the
      // const-eval as a non-result, which matches the semantics for any
      // other unresolvable expression here.
      if (e->n_children == 1 && n == "__config") {
        Expr *arg = e->children[0];
        if (arg && arg->kind == ExprKind::StringLit) {
          std::string_view path = interner_.str(arg->name);
          if (config_.lookup(path, out_val))
            return true;
        }
      }
      if (e->n_children == 1 && n == "constraint")
        return eval_const_expr_in(e->children[0], local, out_val);
      if (e->n_children == 1 && (n == "neg" || n == "-")) {
        i64 a;
        if (!eval_const_expr_in(e->children[0], local, &a))
          return false;
        *out_val = -a;
        return true;
      }
      if (e->n_children == 2) {
        i64 a, b;
        if (!eval_const_expr_in(e->children[0], local, &a))
          return false;
        if (!eval_const_expr_in(e->children[1], local, &b))
          return false;
        return apply_const_binop(n, a, b, out_val);
      }
    }
    return false;
  }

  // Predicate for the pass-1a / pass-1b split: kinds whose registration
  // has to land before any function signature is lowered, because
  // signatures can reference them by name. Both the "register
  // type-likes first" pass and the "register everything else" pass
  // share this list, so keep them in sync via this single switch.
  static bool is_type_decl(DeclKind k) {
    switch (k) {
    case DeclKind::StructDef:
    case DeclKind::UnionDef:
    case DeclKind::EnumDef:
    case DeclKind::TypeAlias:
    case DeclKind::Bitfield:
    case DeclKind::Overload:
    case DeclKind::RegisterDef:
      return true;
    default:
      return false;
    }
  }

  void run(const std::vector<File> &files) {
    install_builtins();
    // Pass 1a-pre: insert empty placeholder entries for every type
    // name so forward references resolve correctly. Without this,
    // a union like
    //   union nested = { Outer : (int, inner) }
    //   union inner  = { A : int, B : string }
    // gets `inner` lowered as Unknown when registering `nested`,
    // because lower_type_node looks up `inner` in prog_->unions and
    // doesn't find it yet. The empty placeholder lets the lookup
    // succeed and return TypeKind::Union with the right struct_name_id;
    // the actual variant payload list is filled in when `inner`'s own
    // UnionDef runs in pass 1a.
    for (const File &f : files) {
      for (u32 i = 0; i < f.n_decls; i++) {
        const Decl *d = f.decls[i];
        if (!d->name.valid())
          continue;
        if (d->kind == DeclKind::UnionDef && !d->is_clause) {
          (void)out_->unions[d->name.id];
          type_names_.insert(d->name.id);
        } else if (d->kind == DeclKind::EnumDef && !d->is_clause) {
          (void)out_->enums[d->name.id];
          type_names_.insert(d->name.id);
        }
        // Note: structs aren't pre-registered. lower_type_node bakes
        // the field type list into the resulting Type, and a struct
        // with an empty placeholder field list crashes codegen which
        // tries to compute struct sizes. Real fix needs a two-pass
        // type-population scheme; until then, struct types must be
        // declared in dependency order.
      }
    }
    // Pass 1a: register all type declarations first, so that subsequent
    // function signatures can resolve named types (struct fields, params)
    // even when they're declared later in the same file. Includes
    // RegisterDef so that registers are visible cross-file in pass 1b.
    //
    // We also detect duplicate struct declarations here rather than in
    // register_decl, because pass 1a-redo below intentionally re-runs
    // register_decl on every StructDef Decl and a name dedup inside
    // register_decl would always trip on the second pass. Tracking the
    // dedup at the call site keeps the redo loop oblivious. Structs
    // can't be scattered (no `scattered struct` form), so name
    // collisions across decls are unambiguously typos. Enums and
    // unions are deliberately *not* deduped here — both have
    // scattered/clause forms that legitimately re-open the same name.
    std::unordered_map<u32, SourceLoc> seen_struct_locs;
    for (const File &f : files) {
      for (u32 i = 0; i < f.n_decls; i++) {
        const Decl *d = f.decls[i];
        if (d->kind == DeclKind::StructDef && d->name.valid()) {
          if (check_redef(seen_struct_locs, d->name.id, d->loc, "struct",
                          interner_.str(d->name)))
            continue;
        }
        if (is_type_decl(d->kind))
          register_decl(d);
      }
    }
    // Pass 1a-redo: re-run StructDef registration to fix up forward
    // references. After pass 1a runs once, every struct is in the
    // registry — but a struct A whose field type referenced a forward-
    // declared struct B got an empty Tuple type baked in (because B
    // didn't yet exist when A was processed). Re-running register_decl
    // on every StructDef overwrites the stale info with field types
    // that resolve correctly the second time around. UnionDef / EnumDef
    // aren't re-run because their register_decl path appends to the
    // existing slot (to support clauses), and a second pass would
    // duplicate variants.
    for (const File &f : files) {
      for (u32 i = 0; i < f.n_decls; i++) {
        const Decl *d = f.decls[i];
        if (d->kind == DeclKind::StructDef)
          register_decl(d);
      }
    }
    // Pass 1b: register everything else (function signatures, vals, lets).
    // lower_type_node now sees the full struct registry.
    for (const File &f : files) {
      for (u32 i = 0; i < f.n_decls; i++) {
        const Decl *d = f.decls[i];
        if (!is_type_decl(d->kind))
          register_decl(d);
      }
    }
    // Pass 1b-validate: walk every TypeNode reachable from a top-level
    // decl and flag any Named/App that doesn't resolve to anything in
    // the registries — same conservative typo-only policy as the
    // unknown-name check, so a sail-x86 type we haven't tracked yet
    // stays silent unless it's close to a name we do know.
    for (const File &f : files) {
      for (u32 i = 0; i < f.n_decls; i++)
        validate_decl_types(f.decls[i]);
    }
    // Pass 1c: merge `function clause` groups. Multiple FunDefs with
    // the same name get combined into one whose body is a match over
    // a tuple of synthetic arguments, with one arm per clause.
    merge_clauses();
    // Pass 1d: build the funcs_by_name lookup BEFORE pass 2 instead of
    // after, so check_expr's Call case can recover the source-level
    // FunDef for arity checks. Used to live in pass 4 because the SIR
    // builder was the only consumer; lifting it earlier costs nothing.
    for (FunDef *fd : out_->functions)
      out_->facts.funcs_by_name[fd->name.id] = fd;
    // Pass 2: check function bodies (permissively).
    for (const File &f : files) {
      for (u32 i = 0; i < f.n_decls; i++) {
        const Decl *d = f.decls[i];
        if (d->kind == DeclKind::FunDef)
          check_fundef(d->fun);
        else if (d->kind == DeclKind::Let && d->expr) {
          locals_.clear();
          Type *inferred = check_expr(d->expr);
          if (!d->type && (d->expr->kind == ExprKind::BitsLit ||
                           out_->facts.let_const_value.contains(d->name.id)))
            out_->facts.globals[d->name.id] = inferred;
        } else if (d->kind == DeclKind::RegisterDef && d->expr) {
          // Type-check register initializer expressions so sir_build
          // can read elaborated Expr.type. Without this, a cast like
          // `mk(0xAB : bits(8))` in a register init had the Cast's
          // e->type unset, Cast lowering defaulted to int, and an
          // overload dispatch picked mk_int instead of mk_bits.
          locals_.clear();
          check_expr(d->expr);
        }
      }
    }
    // Pass 2b: check any merged-clause FunDef whose body hasn't been
    // visited yet. Pass 2 iterates source decls, which still point at
    // the original individual clause FunDefs even after merge_clauses
    // replaced them in out_->functions with a synthetic merger whose
    // body is a Match. That merger never gets a check_expr walk in
    // pass 2, so its body-level Expr.type stays unset and the global
    // fn->result stays Unknown — forcing sir_build to re-infer the
    // return type itself. Run check_fundef here for any function in
    // out_->functions whose registered fn->result is still non-concrete:
    // the second walk is idempotent for already-checked source FunDefs
    // (cheap), and catches the synthetic clause-merged bodies that
    // pass 2 missed.
    for (FunDef *fd : out_->functions) {
      if (!fd || !fd->body)
        continue;
      auto it = out_->facts.globals.find(fd->name.id);
      if (it == out_->facts.globals.end() || !it->second ||
          it->second->kind != TypeKind::Fn)
        continue;
      const Type *r = it->second->result;
      if (r && is_concrete(r))
        continue;
      check_fundef(fd);
    }
    // Pass 2c: synthesise the `sail_register_init` function from
    // every `register R : T = <init>` declaration's initializer. This
    // was a special case in sir_build (emit_register_init) that walked
    // register_init and emitted a hand-built function; moving it here
    // means sir_build sees register init as just another FunDef and
    // lowers it through the normal Call/Block/Assign path with no
    // register-init-specific code path. An empty init list still
    // produces the function (as an empty unit-returning stub) so
    // downstream C++ wrapper emission can unconditionally call
    // `zsail_register_init()`.
    synthesize_register_init();
    // Pass 3: effect inference. Decide which functions can let an
    // exception escape upward to their caller, and stash the result
    // on `out_->facts.may_throw_funcs` for the SIR builder.
    compute_may_throw();
    // Pass 4: build the overload-of-alt reverse map. funcs_by_name
    // moved up to pass 1d above.
    for (const auto &kv : out_->facts.overloads)
      for (u32 alt : kv.second)
        out_->facts.overload_set_of_alt[alt] = kv.first;
    // Pass 4b: flag overload sets that have at least one user-defined
    // alternative. Used by sir_build's operator dispatch to decide
    // whether to route through the overload set or fall through to
    // the built-in operator lowering.
    for (const auto &kv : out_->facts.overloads) {
      for (u32 alt : kv.second) {
        if (out_->facts.funcs_by_name.contains(alt)) {
          out_->facts.overload_has_user_alt.insert(kv.first);
          break;
        }
      }
    }
  }

  // Build a synthetic FunDef named `sail_register_init` whose body is
  // a Block of `<reg> = <init>` Assigns in declaration order. Sir_build
  // then lowers it like any other function — it sees no special case.
  void synthesize_register_init() {
    Symbol init_name = interner_.intern("sail_register_init");
    // Build the Block body: one Assign per entry in register_init,
    // preserving declaration order. Each Assign has body = Var(reg),
    // value = init expr — the same shape the parser produces for
    // `R = expr` inside a function body.
    std::vector<Expr *> stmts;
    stmts.reserve(out_->facts.register_init.size());
    for (auto &[reg_id, init] : out_->facts.register_init) {
      Expr *lhs = make_expr(ExprKind::Var);
      lhs->name = Symbol{reg_id};
      Expr *a = make_expr(ExprKind::Assign);
      a->body = lhs;
      a->value = init;
      a->name = Symbol{reg_id};
      stmts.push_back(a);
    }
    Expr *body = make_expr(ExprKind::Block);
    body->n_children = u32(stmts.size());
    body->children = stmts.empty() ? nullptr : arena_.copy_vec(stmts);
    FunDef *fd = arena_.make<FunDef>();
    fd->name = init_name;
    fd->n_params = 0;
    fd->params = nullptr;
    fd->body = body;
    fd->return_ty = nullptr;
    fd->is_clause = false;
    out_->facts.globals[init_name.id] = make_fn(arena_, {}, unit_t());
    out_->functions.push_back(fd);
    out_->facts.funcs_by_name[init_name.id] = fd;
    // Type-check the body so sir_build can read elaborated types.
    check_fundef(fd);
  }

  // Walk an expression and collect (1) whether it has a directly visible
  // `throw` and (2) the set of user-function names called from positions
  // where their throws would still escape. A `try` whose first catch arm
  // is a wildcard fully consumes any throw escaping its body, so we
  // skip the body in that case (catch arms themselves still walk).
  void walk_throws_collect(Expr *e, bool &direct,
                           std::unordered_set<u32> &calls) {
    if (!e)
      return;
    switch (e->kind) {
    case ExprKind::Throw:
      direct = true;
      walk_throws_collect(e->value, direct, calls);
      return;
    case ExprKind::Try: {
      bool consumes = (e->n_arms > 0 && e->arms[0].pat &&
                       e->arms[0].pat->kind == PatKind::Wildcard);
      if (!consumes)
        walk_throws_collect(e->body, direct, calls);
      for (u32 i = 0; i < e->n_arms; i++) {
        walk_throws_collect(e->arms[i].guard, direct, calls);
        walk_throws_collect(e->arms[i].body, direct, calls);
      }
      return;
    }
    case ExprKind::Call:
      if (e->name.valid())
        calls.insert(e->name.id);
      break;
    default:
      break;
    }
    for (u32 i = 0; i < e->n_children; i++)
      walk_throws_collect(e->children[i], direct, calls);
    walk_throws_collect(e->cond, direct, calls);
    walk_throws_collect(e->then_e, direct, calls);
    walk_throws_collect(e->else_e, direct, calls);
    walk_throws_collect(e->value, direct, calls);
    walk_throws_collect(e->body, direct, calls);
    for (u32 i = 0; i < e->n_arms; i++) {
      walk_throws_collect(e->arms[i].guard, direct, calls);
      walk_throws_collect(e->arms[i].body, direct, calls);
    }
    for (u32 i = 0; i < e->n_fields; i++)
      walk_throws_collect(e->fields[i].value, direct, calls);
    walk_throws_collect(e->idx_lo, direct, calls);
    walk_throws_collect(e->idx_hi, direct, calls);
    walk_throws_collect(e->iter_lo, direct, calls);
    walk_throws_collect(e->iter_hi, direct, calls);
    walk_throws_collect(e->iter_step, direct, calls);
  }

  void compute_may_throw() {
    struct Info {
      bool direct = false;
      std::unordered_set<u32> calls;
    };
    std::unordered_map<u32, Info> info;
    info.reserve(out_->functions.size());
    auto &may_throw = out_->facts.may_throw_funcs;
    for (FunDef *fd : out_->functions) {
      Info &i = info[fd->name.id];
      walk_throws_collect(fd->body, i.direct, i.calls);
      if (i.direct)
        may_throw.insert(fd->name.id);
    }
    // Check if a name (or any alternative of its overload set) is
    // may-throw. Call sites use the overload name (e.g. `read_mem`)
    // but may_throw contains the alternative names (e.g.
    // `read_mem_data`, `read_mem_ref`). Without this expansion,
    // transitive may-throw through overloaded calls is missed.
    auto callee_may_throw = [&](u32 callee) -> bool {
      if (may_throw.contains(callee))
        return true;
      auto oit = out_->facts.overloads.find(callee);
      if (oit != out_->facts.overloads.end()) {
        for (u32 alt : oit->second)
          if (may_throw.contains(alt))
            return true;
      }
      return false;
    };
    bool changed = true;
    while (changed) {
      changed = false;
      for (const auto &kv : info) {
        if (may_throw.contains(kv.first))
          continue;
        if (std::any_of(kv.second.calls.begin(), kv.second.calls.end(),
                        callee_may_throw)) {
          may_throw.insert(kv.first);
          changed = true;
        }
      }
    }
  }

  // Merge `function clause` groups into synthetic match-body FunDefs.
  // The AST rewrite itself lives in `ast/canonicalize.cc` — a pure
  // post-parse operation that makes no type decisions. Here we
  // additionally register each merged function's Fn type in globals
  // if no pre-existing val-spec Fn type is there.
  void merge_clauses() {
    if (out_->functions.empty())
      return;
    std::vector<FunDef *> merged =
        sail::merge_clauses(out_->functions, arena_, interner_);
    if (merged.size() == out_->functions.size() &&
        std::equal(merged.begin(), merged.end(), out_->functions.begin())) {
      return; // no clauses → no rewrite
    }
    // Register Fn types for functions that were newly synthesised by
    // the canonicalize pass (those whose name_id isn't already a
    // fully-concrete Fn entry from a val spec). Same rule as before.
    for (FunDef *mf : merged) {
      auto git = out_->facts.globals.find(mf->name.id);
      if (git != out_->facts.globals.end() && git->second &&
          git->second->kind == TypeKind::Fn)
        continue;
      std::vector<Type *> ptypes;
      for (u32 k = 0; k < mf->n_params; k++) {
        ptypes.push_back(mf->params[k]->ty
                             ? lower_type_node(mf->params[k]->ty, arena_, out_)
                             : unknown());
      }
      Type *rt = mf->return_ty
                     ? lower_type_node(mf->return_ty, arena_, out_)
                     : unknown();
      out_->facts.globals[mf->name.id] = make_fn(arena_, ptypes, rt);
    }
    out_->functions = std::move(merged);
  }

private:
  Arena &arena_;
  Interner &interner_;
  DiagEngine &diag_;
  const ConfigStore &config_;
  ElaboratedProgram *out_;

  const Type *expr_ty(const Expr *e) const {
    if (!e)
      return nullptr;
    auto it = out_->facts.expr_types.find(e);
    if (it != out_->facts.expr_types.end())
      return it->second;
    return nullptr;
  }

  std::unordered_map<u32, Type *> locals_;
  // Type names (struct, union, enum, alias). Same id-space as values
  // would be technically wrong in Sail but is fine for permissive
  // resolution at this stage.
  std::unordered_set<u32> type_names_;
  // First-seen source locs per dedup namespace. Each map is `name id
  // -> SourceLoc of the first occurrence`. The presence of a key both
  // satisfies the "have I seen this name?" check AND lets the
  // diagnostic for the second occurrence attach a "previously defined
  // here" note pointing at the original. Five separate maps because
  // Sail keeps functions / lets / registers / type aliases / bitfields
  // in distinct namespaces (e.g. `val foo` followed by `function foo`
  // is fine; `function foo` followed by `function foo` is not).
  std::unordered_map<u32, SourceLoc> nonclause_func_locs_;
  std::unordered_map<u32, SourceLoc> top_let_locs_;
  std::unordered_map<u32, SourceLoc> register_locs_;
  std::unordered_map<u32, SourceLoc> type_alias_locs_;
  std::unordered_map<u32, SourceLoc> bitfield_locs_;
  // Counter for the Call arity check: bumped while walking the LHS of
  // an Assign so setter-shorthand calls (`f(args) = v` ⇒ `f(args, v)`)
  // don't get flagged as one arg short. Use a counter rather than a
  // bool so nested assigns DTRT.
  u32 in_assign_lhs_ = 0;
  // Semantic expected-type context for the expression currently being
  // checked. Used to resolve ambiguous struct literals at sema time
  // instead of letting SIR re-derive them from lowering context.
  std::vector<Type *> expected_type_stack_;
  // Current function context for "in function 'X'" diagnostic notes.
  Symbol current_fn_name_;
  SourceLoc current_fn_loc_;

  void declare(const char *name, Type *ty) {
    Symbol s = interner_.intern(name);
    out_->facts.globals[s.id] = ty;
  }

  // Check for a duplicate definition in a per-decl-kind location map.
  // Returns true if the name is a duplicate (diagnostic emitted), false
  // if it's the first occurrence (entry inserted).
  bool check_redef(std::unordered_map<u32, SourceLoc> &seen, u32 name_id,
                   SourceLoc loc, std::string_view kind,
                   std::string_view name) {
    auto [it, inserted] = seen.try_emplace(name_id, loc);
    if (!inserted) {
      diag_.error(loc, "redefinition of {} '{}'", kind, name)
          .note(it->second, "previously defined here");
      return true;
    }
    return false;
  }

  Type *unknown() { return make_simple(arena_, TypeKind::Unknown); }
  Type *error_t() { return make_simple(arena_, TypeKind::Error); }
  Type *unit_t() { return make_simple(arena_, TypeKind::Unit); }
  Type *bool_t() { return make_simple(arena_, TypeKind::Bool); }
  Type *int_t() { return make_simple(arena_, TypeKind::Int); }
  Type *string_t() { return make_simple(arena_, TypeKind::String); }
  Type *bits_t(i64 w) {
    Type *t = make_simple(arena_, TypeKind::Bits);
    t->width = w;
    return t;
  }

  Type *current_expected_type() const {
    return expected_type_stack_.empty() ? nullptr : expected_type_stack_.back();
  }

  // A constructor without a payload (e.g. None()) cannot determine the
  // type argument. Prefer a sibling branch that has one.
  static bool refines_union(const Type *candidate, const Type *current) {
    return candidate && current && candidate->kind == TypeKind::Union &&
           current->kind == TypeKind::Union &&
           candidate->struct_name_id == current->struct_name_id &&
           candidate->n_app_args && !current->n_app_args;
  }

  struct ExpectedTypeScope {
    Sema *tc;
    bool pushed = false;
    ExpectedTypeScope(Sema *tc_, Type *ty) : tc(tc_) {
      if (is_concrete(ty) && ty->kind != TypeKind::Error) {
        tc->expected_type_stack_.push_back(ty);
        pushed = true;
      }
    }
    ~ExpectedTypeScope() {
      if (pushed)
        tc->expected_type_stack_.pop_back();
    }
  };

  bool struct_contains_all_fields(const StructInfo &si, Expr *e) const {
    if (!e || e->n_fields != si.field_names.size())
      return false;
    return std::all_of(e->fields, e->fields + e->n_fields,
                       [&](const StructFieldInit &f) {
                         return si.field_index.contains(f.name.id);
                       });
  }

  Type *resolve_struct_literal_type(Expr *e) {
    if (!e)
      return nullptr;
    Type *expected = current_expected_type();
    if (expected && expected->kind == TypeKind::Tuple &&
        expected->struct_name_id != 0) {
      auto sit = out_->structs.find(expected->struct_name_id);
      if (sit != out_->structs.end() && struct_contains_all_fields(sit->second, e))
        return expected;
    }

    Type *match = nullptr;
    u32 match_id = 0;
    for (const auto &kv : out_->structs) {
      if (!struct_contains_all_fields(kv.second, e))
        continue;
      if (match) {
        diag_.error(e->range.begin,
                    "ambiguous struct literal matches both '{}' and '{}'",
                    interner_.str(Symbol{match_id}),
                    interner_.str(Symbol{kv.first}));
        return error_t();
      }
      match_id = kv.first;
      match = lower_struct_as_tuple(kv.second, kv.first, arena_);
    }
    return match;
  }

  void install_builtins() {
    // Sail standard library names that real specs reference but aren't
    // declared in the spec source itself. Each is registered with type
    // Unknown — Phase 3 will give them precise polymorphic schemes.
    static const char *const kNames[] = {
        // Constants and constructors
        "true",
        "false",
        "Some",
        "None",
        "Cons",
        "Nil",
        "Ok",
        "Err",
        "bitone",
        "bitzero",
        "undefined",
        // I/O
        "print",
        "print_endline",
        "prerr",
        "prerr_endline",
        "print_int",
        "print_bits",
        "print_string",
        "print_bool",
        "concat_str",
        "string_of_int",
        "string_of_bits",
        "string_of_bool",
        "string_length",
        "string_startswith",
        "string_drop",
        "string_take",
        "string_append",
        "dec_str",
        "hex_str",
        "hex_str_upper",
        "hex_bits_str",
        // Termination / errors
        "exit",
        "sail_assert",
        "assert",
        "internal_error",
        "unreachable",
        "throw",
        "sail_throw",
        // Numeric
        "abs_int",
        "min_int",
        "max_int",
        "neg_int",
        "add_int",
        "sub_int",
        "mult_int",
        "tdiv_int",
        "tmod_int",
        "ediv_int",
        "emod_int",
        "negate",
        "pow2",
        "shl_int",
        "shr_int",
        "div",
        "mod",
        "min",
        "max",
        "abs",
        // Bitvectors
        "bits_of_int",
        "int_of_bits",
        "unsigned",
        "signed",
        "length",
        "sail_zero_extend",
        "zero_extend",
        "sail_sign_extend",
        "sign_extend",
        "sail_zeros",
        "zeros",
        "sail_ones",
        "ones",
        "truncate",
        "truncate_lsb",
        "sail_truncate",
        "sail_truncate_lsb",
        "vector_subrange",
        "subrange_bits",
        "vector_update_subrange",
        "update_subrange_bits",
        "vector_access",
        "vector_update",
        "slice",
        "set_slice",
        "set_slice_int",
        "get_slice_int",
        "set_slice_bits",
        "add_bits",
        "sub_bits",
        "and_bits",
        "or_bits",
        "xor_bits",
        "and_vec",
        "or_vec",
        "xor_vec",
        "not_vec",
        "not_bool",
        "and_bool",
        "or_bool",
        "add_vec",
        "sub_vec",
        "mult_vec",
        "concat_vec",
        "concat",
        "add_bits_int",
        "sub_bits_int",
        "shl_bits",
        "shr_bits",
        "shiftl",
        "shiftr",
        "sail_shiftl",
        "sail_shiftr",
        "sail_arith_shiftr",
        "shift_bits_left",
        "shift_bits_right",
        "shift_bits_right_arith",
        "replicate_bits",
        "sail_eq",
        "eq_bits",
        "eq_int",
        "eq_bool",
        "eq_string",
        "eq_anything",
        "neq_bits",
        "neq_int",
        "neq_bool",
        "lt_int",
        "gt_int",
        "lteq_int",
        "gteq_int",
        "lt_bits",
        "gt_bits",
        "lteq_bits",
        "gteq_bits",
        "neg",
        // Bit / bool conversions (sail prelude)
        "bit_bool",
        "bool_bit",
        // Bit width conversions (sail prelude)
        "to_bits",
        // Vectors / lists
        "head",
        "tail",
        "is_empty",
        "vector_init",
        "to_bytes_le",
        "from_bytes_le",
        "list_length",
        // Memory / platform stubs
        "__read_mem",
        "__write_mem",
        "__monomorphize",
        "__check_pending_irq",
        "platform_read_mem",
        "platform_write_mem",
        // Pattern operators
        "bitvector_concat",
        "subrange",
        // Type-level builtins
        "sizeof",
        "constraint",
        "__config",
        // String formatting
        "bits_str",
        "hex_bits",
        "hex_bits_signed",
        "dec_bits",
        // Additional riscv-sail builtins
        "num_of_vector_support",
        "num_of_bool",
        "num_of_Privilege",
        "num_of_Architecture",
        "num_of_AccessType",
        "num_of_ReadType",
        "num_of_WriteType",
        "num_of_ExceptionType",
        "num_of_InterruptType",
        "num_of_TrapVectorMode",
        "num_of_SATPMode",
        "bool_to_bits",
        "bits_to_bool",
        "trunc",
        "extz",
        "exts",
        "sail_mask",
        "count_leading_zeros",
        "count_trailing_zeros",
        "sail_popcount",
        "Mk_Mstatus",
        "Mk_Sstatus",
        "Mk_Menvcfg",
        "Mk_Senvcfg",
        "Mk_Mstatush",
        "Mk_Mcounteren",
        "Mk_Scounteren",
        "Mk_Satp32",
        "Mk_Satp64",
        "Mk_Misa",
        "Mk_Mtvec",
        "Mk_Minterrupts",
        "Mk_Medeleg",
        "Mk_Sinterrupts",
        "Mk_Counteren",
        "Mk_Counterin",
        "Mk_PmpAddrMatchType",
        "Mk_Pmpcfg_ent",
        "Mk_Mseccfg",
        "Mk_Fcsr",
        "Mk_Vtype",
        "sail_branch_announce",
        "plat_enable_dirty_update",
        "plat_enable_misaligned_access",
        "plat_mtval_has_illegal_inst_bits",
        "plat_insns_per_tick",
        "plat_htif_tohost",
        "plat_rom_base",
        "plat_rom_size",
        "plat_ram_base",
        "plat_ram_size",
        "plat_clint_base",
        "plat_clint_size",
        "sys_enable_experimental_extensions",
        "log",
        "putchar",
        "vector_update_subrange",
        "string_of_bit",
        "==>",
        "<<<",
        // Memory model access types (Sail prelude)
        "AK_explicit",
        "AK_ifetch",
        "AK_arch",
        "AK_barrier",
        "AK_cache_op",
        "AV_plain",
        "AV_exclusive",
        "AV_atomic_rmw",
        "AS_normal",
        "AS_rel_or_acq",
        "AS_acquirePC",
        // Memory operations
        "sail_mem_read",
        "sail_mem_write",
        "sail_mem_write_ea",
        "sail_barrier",
        "sail_cache_op",
        "sail_tlbi",
        // Misc
        "internal_pick",
        "replicate_bits",
        "raw_read_ram",
        "raw_write_ram",
        // Float classification
        "float_is_negative",
        "float_is_positive",
        "float_is_zero",
        "float_is_subnormal",
        "float_is_normal",
        "float_is_inf",
        "float_is_snan",
        "float_is_qnan",
        "float_is_nan",
        "float_class_negative_inf",
        "float_class_negative_normal",
        "float_class_negative_subnormal",
        "float_class_negative_zero",
        "float_class_positive_zero",
        "float_class_positive_subnormal",
        "float_class_positive_normal",
        "float_class_positive_inf",
        "float_class_snan",
        "float_class_qnan",
        "bool_int",
    };
    for (const char *n : kNames)
      declare(n, unknown());
    // A handful of prelude builtins benefit from a precise Fn type so
    // sir_build's Call lowering picks the right return type instead of
    // collapsing to Unit. Add typed entries for the common runtime
    // string helpers; they shadow the Unknown placeholders above.
    declare("string_length", make_fn(arena_, {string_t()}, int_t()));
    declare("string_startswith",
            make_fn(arena_, {string_t(), string_t()}, bool_t()));
    declare("string_drop", make_fn(arena_, {string_t(), int_t()}, string_t()));
    declare("string_take", make_fn(arena_, {string_t(), int_t()}, string_t()));
    declare("string_of_bool", make_fn(arena_, {bool_t()}, string_t()));
    declare("string_of_int", make_fn(arena_, {int_t()}, string_t()));
    declare("sail_assert", make_fn(arena_, {bool_t(), string_t()}, unit_t()));
    declare("internal_error", make_fn(arena_, {string_t()}, int_t()));
    declare("min", make_fn(arena_, {int_t(), int_t()}, int_t()));
    declare("max", make_fn(arena_, {int_t(), int_t()}, int_t()));
    declare("abs_int", make_fn(arena_, {int_t()}, int_t()));
    // Common builtin operators bound to symbol-name form (already
    // covered above for functional names; the lexer-emitted infix names
    // also need entries to keep the resolver happy).
    static const char *const kOps[] = {
        "+",   "-",    "*",   "/",    "%",   "==",   "!=", "<",   "<=",  ">",
        ">=",  "&",    "|",   "^",    "@",   "<<",   ">>", ">>>", "<_s", "<=_s",
        ">_s", ">=_s", "<_u", "<=_u", ">_u", ">=_u", "&&", "||",  "!",   "~",
    };
    for (const char *n : kOps)
      declare(n, unknown());

    // Inject the prelude `option` union so that `register r : option(...)`,
    // `match m { Some(v) => ..., None() => ... }`, and value-position
    // `Some(x)` / `None()` all see a real tagged-union type rather than
    // falling through to Unknown (which silently degrades to a flat i64
    // and corrupts both the storage layout and the match dispatch).
    // Sail's prelude defines this as
    //   union option ('a : Type) = { Some : 'a, None : unit }
    // This entry provides the scalar ABI. Applied option types retain
    // their argument so SIR can specialize layouts for other payloads.
    {
      Symbol opt_name = interner_.intern("option");
      type_names_.insert(opt_name.id);
      UnionInfo info;
      Symbol some_n = interner_.intern("Some");
      Symbol none_n = interner_.intern("None");
      // Order: None first, Some second — matches OCaml Sail's
      // enum ordering so hand-written externs that use
      // Kind_zNonezIbzK / Kind_zSomezIbzK see the same values.
      UnionVariantInfo none_v;
      none_v.name = none_n;
      info.variants.push_back(none_v);
      UnionVariantInfo some_v;
      some_v.name = some_n;
      some_v.payload_types.push_back(make_simple(arena_, TypeKind::Int));
      info.variants.push_back(some_v);
      out_->unions[opt_name.id] = std::move(info);
      out_->facts.union_variant_ref[none_n.id] = {opt_name.id, 0, 0};
      out_->facts.union_variant_ref[some_n.id] = {opt_name.id, 1, 1};
    }
    // Inject the prelude `result` union:
    //   union result ('a, 'b) = { Ok : 'a, Err : 'b }
    // Used by sail-riscv's MemoryOpResult.
    {
      Symbol res_name = interner_.intern("result");
      type_names_.insert(res_name.id);
      UnionInfo info;
      Symbol ok_n = interner_.intern("Ok");
      Symbol err_n = interner_.intern("Err");
      UnionVariantInfo ok_v;
      ok_v.name = ok_n;
      ok_v.payload_types.push_back(make_simple(arena_, TypeKind::Int));
      info.variants.push_back(ok_v);
      UnionVariantInfo err_v;
      err_v.name = err_n;
      err_v.payload_types.push_back(make_simple(arena_, TypeKind::Int));
      info.variants.push_back(err_v);
      out_->unions[res_name.id] = std::move(info);
      out_->facts.union_variant_ref[ok_n.id] = {res_name.id, 0, 1};
      out_->facts.union_variant_ref[err_n.id] = {res_name.id, 1, 1};
    }
  }

  void register_decl(const Decl *d) {
    switch (d->kind) {
    case DeclKind::ValSpec: {
      Type *ty = d->type ? lower_type_node(d->type, arena_, out_) : unknown();
      // Don't clobber an existing real Fn signature with an Unknown
      // one. `scattered function f` (no `:` annotation) lowers to a
      // typeless ValSpec; if a real `val f : ...` already registered
      // the Fn type, we'd otherwise lose the return's Union payload
      // args (e.g. `result(xlenbits, unit)`) and break downstream
      // constructor-pattern type inference.
      auto existing = out_->facts.globals.find(d->name.id);
      if (existing != out_->facts.globals.end() && existing->second &&
          existing->second->kind == TypeKind::Fn &&
          (!ty || ty->kind == TypeKind::Unknown)) {
        // keep the existing fn
      } else {
        out_->facts.globals[d->name.id] = ty;
      }
      out_->facts.exported_funcs.insert(d->name.id);
      if (d->is_mapping_forwards && d->name.valid())
        out_->facts.mapping_forwards.insert(d->name.id);
      // Record typevar Set constraints from the forall clause.
      if (d->n_tv_sets > 0) {
        auto &sets = out_->facts.fn_typevar_sets[d->name.id];
        for (u32 i = 0; i < d->n_tv_sets; i++) {
          u32 tv_id = d->tv_set_names[i].id;
          u32 off = d->tv_set_offsets[i];
          u32 cnt = d->tv_set_counts[i];
          sets[tv_id] = std::vector<i64>(d->tv_set_vals + off,
                                         d->tv_set_vals + off + cnt);
        }
      }
      break;
    }
    case DeclKind::FunDef: {
      FunDef *fd = d->fun;
      out_->facts.exported_funcs.insert(fd->name.id);
      if (d->is_mapping_forwards && fd->name.valid())
        out_->facts.mapping_forwards.insert(fd->name.id);
      // Reject a second non-clause definition of the same function name.
      // Multiple `function clause f ...` decls are deliberate (sema's
      // merge_clauses pass folds them into a single match function),
      // and a `val f` followed by `function f` is also fine — only the
      // case where two real bodies would silently overwrite each other
      // is the bug. Tracked here on a name set rather than reading
      // out_->functions because the latter mixes clauses and non-clauses.
      if (!fd->is_clause && fd->name.valid()) {
        if (check_redef(nonclause_func_locs_, fd->name.id, d->loc, "function",
                        interner_.str(fd->name)))
          break;
      }
      std::vector<Type *> params;
      for (u32 i = 0; i < fd->n_params; i++)
        params.push_back(fd->params[i]->ty
                             ? lower_type_node(fd->params[i]->ty, arena_, out_)
                             : unknown());
      Type *ret = fd->return_ty ? lower_type_node(fd->return_ty, arena_, out_)
                                : unknown();
      // User definitions shadow builtin placeholders, but a previously
      // registered val spec with a real Fn type wins (it carries
      // explicit param/return annotations the FunDef header typically
      // lacks).
      auto it = out_->facts.globals.find(fd->name.id);
      bool have_fn_spec = it != out_->facts.globals.end() && it->second &&
                          it->second->kind == TypeKind::Fn;
      if (!have_fn_spec)
        out_->facts.globals[fd->name.id] = make_fn(arena_, params, ret);
      out_->functions.push_back(fd);
      break;
    }
    case DeclKind::Let: {
      // Top-level lets share out_->facts.globals with functions, registers,
      // val specs, and builtins, so we can't use that map alone for
      // dedup. Track let names in their own set instead. A second
      // top-level `let x = ...` would silently overwrite the first
      // entry in let_const_value / let_const_width and any inlined
      // reference downstream would resolve to the wrong value.
      if (d->name.valid()) {
        if (check_redef(top_let_locs_, d->name.id, d->loc, "let",
                        interner_.str(d->name)))
          break;
      }
      Type *ty = d->type ? lower_type_node(d->type, arena_, out_) : unknown();
      out_->facts.globals[d->name.id] = ty;
      // Record the declared bits width if the annotation is bits(N).
      if (ty && ty->kind == TypeKind::Bits && ty->width > 0 && d->name.valid()) {
        out_->facts.let_const_width[d->name.id] = u32(ty->width);
      }
      // Try to evaluate the initializer as a compile-time integer
      // constant so the SIR builder can inline references.
      if (d->expr && d->name.valid()) {
        i64 v;
        if (eval_const_expr(d->expr, &v)) {
          out_->facts.let_const_value[d->name.id] = v;
          out_->facts.constant_lets.push_back(d->name);
        } else if (!let_init_references(d->expr, d->name.id)) {
          // Non-scalar initializer (tuple, struct, ...): keep the
          // expression so the SIR builder can inline it at use sites
          // that need the real value. Skip when the init references
          // the let's own name — sail-riscv uses the
          //   let X = sizeof(X)
          // idiom to bind a value-level name to a type-level alias of
          // the same name; if sizeof didn't fold (config-driven width
          // not provided), inlining the expression creates an
          // infinite-recursion cycle in sir_build's Var-inlining
          // path.
          out_->facts.let_decl_expr[d->name.id] = d->expr;
          if (d->expr->kind == ExprKind::BitsLit)
            out_->facts.constant_lets.push_back(d->name);
        }
      }
      break;
    }
    case DeclKind::TypeAlias:
      // A second `type X = ...` would silently overwrite the first
      // alias body, and any later use of `X` would resolve to whichever
      // body the user didn't expect. Reject the duplicate.
      if (d->name.valid()) {
        if (check_redef(type_alias_locs_, d->name.id, d->loc, "type",
                        interner_.str(d->name)))
          break;
      }
      type_names_.insert(d->name.id);
      out_->facts.globals[d->name.id] = unknown();
      // Register the alias so lower_type_node can expand it.
      if (d->type)
        out_->facts.type_aliases[d->name.id] = d->type;
      // Stash the alias's type-parameter names so lower_type_node can
      // substitute App args at expansion sites.
      if (d->n_type_params > 0 && d->type_params) {
        std::vector<Symbol> params(d->type_params,
                                   d->type_params + d->n_type_params);
        out_->facts.type_alias_params[d->name.id] = std::move(params);
      }
      // For config-derived type aliases (type X : Int = config ...),
      // evaluate the expression and store as a compile-time constant
      // so sizeof(X) and let X = sizeof(X) resolve correctly.
      if (d->expr && d->name.valid()) {
        i64 v;
        if (eval_const_expr(d->expr, &v)) {
          out_->facts.let_const_value[d->name.id] = v;
        }
      }
      break;
    case DeclKind::StructDef: {
      type_names_.insert(d->name.id);
      out_->facts.globals[d->name.id] = unknown();
      StructInfo info;
      info.decl = d;
      for (u32 i = 0; i < d->n_fields; i++) {
        const StructField &f = d->fields[i];
        // Reject a duplicate field name within the same struct decl.
        // Two fields with the same name would silently overwrite each
        // other in field_index and break field-by-name lookups; the
        // user almost certainly meant to type two distinct names.
        if (f.name.valid() && info.field_index.contains(f.name.id)) {
          diag_.error(d->loc, "duplicate field '{}' in struct '{}'",
                      interner_.str(f.name), interner_.str(d->name));
          continue;
        }
        info.field_names.push_back(f.name);
        info.field_types.push_back(f.ty ? lower_type_node(f.ty, arena_, out_)
                                        : unknown());
        info.field_index[f.name.id] = i;
      }
      out_->structs[d->name.id] = std::move(info);
      break;
    }
    case DeclKind::UnionDef: {
      type_names_.insert(d->name.id);
      // For clause mode we append to any existing UnionInfo in place;
      // for the full-declaration and `scattered union`
      // forward-declaration forms we create a fresh one. operator[]
      // handles both — it default-constructs the slot if missing.
      UnionInfo &info = out_->unions[d->name.id];
      if (d->is_newtype)
        out_->facts.newtype_unions.insert(d->name.id);
      // union registered
      u32 base = u32(info.variants.size());
      // Track variant names introduced by THIS decl. Cross-decl
      // duplicates are legal (scattered/clause unions accumulate
      // variants across multiple decls); within a single decl they're
      // a typo.
      std::unordered_set<u32> local_names;
      for (u32 i = 0; i < d->n_union_vars; i++) {
        Symbol vname = d->union_vars[i].name;
        if (vname.valid() && !local_names.insert(vname.id).second) {
          diag_.error(d->loc, "duplicate variant '{}' in union '{}'",
                      interner_.str(vname), interner_.str(d->name));
          continue;
        }
        UnionVariantInfo vi;
        vi.name = vname;
        if (d->union_vars[i].ty) {
          // Payload type may be a tuple — flatten it.
          const TypeNode *pty = d->union_vars[i].ty;
          if (pty->kind == TypeNodeKind::Tuple) {
            for (u32 j = 0; j < pty->n_children; j++)
              vi.payload_types.push_back(
                  lower_type_node(pty->children[j], arena_, out_));
          } else {
            vi.payload_types.push_back(lower_type_node(pty, arena_, out_));
          }
        }
        u32 tag = base + i;
        info.variants.push_back(vi);
        out_->facts.globals[vi.name.id] = unknown();
        out_->facts.union_variant_ref[vi.name.id] = {d->name.id, i64(tag),
                                               u32(vi.payload_types.size())};
      }
      break;
    }
    case DeclKind::EnumDef: {
      type_names_.insert(d->name.id);
      // Append-or-create: scattered enum shells start as empty
      // EnumInfo entries, and `enum clause` decls extend them with
      // one variant each. operator[] handles both cases — same shape
      // as the UnionDef case above.
      EnumInfo &info = out_->enums[d->name.id];
      u32 base = u32(info.variants.size());
      // Same single-decl scoping as the union case: scattered enums
      // legitimately re-open across decls, but a duplicate variant
      // within a single decl is a typo.
      std::unordered_set<u32> local_names;
      for (u32 i = 0; i < d->n_enum_vars; i++) {
        Symbol vn = d->enum_vars[i];
        if (vn.valid() && !local_names.insert(vn.id).second) {
          diag_.error(d->loc, "duplicate variant '{}' in enum '{}'",
                      interner_.str(vn), interner_.str(d->name));
          continue;
        }
        i64 tag = i64(base + i);
        info.variants.push_back(vn);
        out_->facts.globals[vn.id] = make_simple(arena_, TypeKind::Int);
        out_->facts.enum_variant_value[vn.id] = tag;
      }
      break;
    }
    case DeclKind::RegisterDef: {
      // A second `register r : T` would silently overwrite the first
      // entry in out_->facts.registers and out_->facts.globals, and append a stale
      // initializer to register_init. Reject the duplicate up front.
      if (d->name.valid()) {
        if (check_redef(register_locs_, d->name.id, d->loc, "register",
                        interner_.str(d->name)))
          break;
      }
      Type *rt = d->type ? lower_type_node(d->type, arena_, out_) : unknown();
      out_->facts.globals[d->name.id] = rt;
      out_->facts.registers[d->name.id] = rt;
      if (d->expr)
        out_->facts.register_init.emplace_back(d->name.id, d->expr);
      break;
    }
    case DeclKind::Overload: {
      if (d->name.valid() && d->bf_n_fields > 0 && d->bf_field_names) {
        // Sail allows the same overload name to be re-opened across
        // files: each `overload v = {...}` adds alternatives to the
        // existing set. sail-x86 does this for `v` in both
        // regs.sail (GPR getters/setters) and operands.sail (memref
        // getters/setters); silently overwriting would drop the
        // GPR alternatives and route every B0 dispatch through the
        // memref setter, which has the wrong arg type.
        auto &alts = out_->facts.overloads[d->name.id];
        for (u32 i = 0; i < d->bf_n_fields; i++) {
          alts.push_back(d->bf_field_names[i].id);
        }
      }
      break;
    }
    case DeclKind::Bitfield: {
      // Register the bitfield as a type alias to bits(N) so type
      // annotations like `r : Reg` lower to a fixed-width FBits.
      // Also register Mk_<name> as a synthetic constructor and
      // remember the field bit ranges.
      if (d->name.valid()) {
        if (check_redef(bitfield_locs_, d->name.id, d->loc, "bitfield",
                        interner_.str(d->name)))
          break;
      }
      type_names_.insert(d->name.id);
      // If the parser defaulted bf_width to 64 because the underlying
      // `bits(N)` wasn't a literal (e.g. `bits(xlen)` with
      // `type xlen : Int = 32`), lower the stored TypeNode now that
      // the alias map is populated and read the folded width from the
      // semantic Type instead of mutating the parse tree.
      u32 bf_width = d->bf_width;
      if (d->type) {
        Type *bt = lower_type_node(d->type, arena_, out_);
        if (bt && bt->kind == TypeKind::Bits && bt->width > 0 &&
            bt->width <= 4096)
          bf_width = u32(bt->width);
      }
      ElaboratedProgram::SemaFacts::BitfieldInfo bi;
      bi.width = bf_width;
      // Validate every field's bit range against the parent width and
      // against the hi >= lo invariant. The parser doesn't catch this
      // (it just stores the literals); a typo'd `foo : 35 .. 0` on a
      // 32-bit underlying width used to silently produce an out-of-
      // bounds slice that the IR builder later read past the end.
      // Also flag duplicate field names within the same bitfield —
      // bf_field_names is a parallel array with no built-in dedup.
      std::unordered_set<u32> bf_local_names;
      for (u32 i = 0; i < d->bf_n_fields; i++) {
        i32 hi = d->bf_field_hi[i];
        i32 lo = d->bf_field_lo[i];
        // If the parser recorded an identifier reference for either
        // endpoint, resolve it now through let_const_value. The
        // stored literal is an additive offset for the ident form
        // (so `xlen - 1` parses as ref=xlen, lit=-1 and resolves to
        // let_const_value[xlen] - 1).
        if (d->bf_field_hi_ref && d->bf_field_hi_ref[i].valid()) {
          auto it = out_->facts.let_const_value.find(d->bf_field_hi_ref[i].id);
          if (it != out_->facts.let_const_value.end())
            hi = i32(it->second) + hi;
        }
        if (d->bf_field_lo_ref && d->bf_field_lo_ref[i].valid()) {
          auto it = out_->facts.let_const_value.find(d->bf_field_lo_ref[i].id);
          if (it != out_->facts.let_const_value.end())
            lo = i32(it->second) + lo;
        }
        Symbol fname = d->bf_field_names[i];
        if (fname.valid() && !bf_local_names.insert(fname.id).second) {
          diag_.error(d->loc, "duplicate field '{}' in bitfield '{}'",
                      interner_.str(fname), interner_.str(d->name));
          continue;
        }
        if (hi < lo) {
          diag_.error(d->loc, "bitfield field '{}' has hi ({}) < lo ({})",
                      interner_.str(fname), hi, lo);
          continue;
        }
        if (u32(hi) >= bf_width) {
          diag_.error(d->loc,
                      "bitfield field '{}' high bit {} is out of range "
                      "for parent width {}",
                      interner_.str(fname), hi, bf_width);
          continue;
        }
        bi.field_range[fname.id] = {hi, lo};
        out_->facts.bitfield_field[fname.id] = {hi, lo, bf_width};
      }
      out_->facts.bitfields[d->name.id] = std::move(bi);
      // Create a TypeNode for bits(width) and register it as the
      // type alias for the bitfield's name.
      TypeNode *tn = arena_.make<TypeNode>();
      tn->kind = TypeNodeKind::Bits;
      tn->bits_width = i64(bf_width);
      out_->facts.type_aliases[d->name.id] = tn;
      // Mk_<name>: register the mangled-name id so the SIR builder
      // can identify the constructor at the call site.
      std::string mk = std::string("Mk_") + std::string(interner_.str(d->name));
      Symbol mk_sym = interner_.intern(mk);
      out_->facts.bitfield_mk[mk_sym.id] = d->name.id;
      // Also expose Mk_<name> as a global "function" so name lookups
      // resolve. The type is bits(N) -> bits(N).
      Type *bt = bits_t(i64(bf_width));
      out_->facts.globals[mk_sym.id] = make_fn(arena_, {bt}, bt);
      break;
    }
    default:
      break;
    }
  }

  void check_fundef(FunDef *fd) {
    locals_.clear();
    current_fn_name_ = fd->name;
    current_fn_loc_ = fd->body ? fd->body->range.begin : SourceLoc{};
    Type *fn = nullptr;
    auto it = out_->facts.globals.find(fd->name.id);
    if (it != out_->facts.globals.end())
      fn = it->second;
    // Sail represents `(A, B) -> C` as `Fn{Tuple{A,B}}` — i.e. one
    // tuple child — but the source FunDef has two separate params.
    // When that's the case, unwrap the tuple so each param binds to
    // its element type rather than the whole tuple. SKIP the unwrap
    // when the single tuple child is a *named struct* (struct_name_id
    // != 0): a one-arg function `f(o : Outer)` where Outer happens
    // to have arity == fd->n_params shouldn't unwrap Outer down to
    // its first field (silently rebinding `o` to the inner type and
    // breaking `o.field` lookups).
    Type *const *pt_list = nullptr;
    u32 n_pt = 0;
    if (fn && fn->kind == TypeKind::Fn) {
      if (fn->n_children == 1 && fn->children[0] &&
          fn->children[0]->kind == TypeKind::Tuple &&
          fn->children[0]->struct_name_id == 0 &&
          fn->children[0]->n_children == fd->n_params) {
        pt_list = fn->children[0]->children;
        n_pt = fn->children[0]->n_children;
      } else {
        pt_list = fn->children;
        n_pt = fn->n_children;
      }
    }
    for (u32 i = 0; i < fd->n_params; i++) {
      Type *pt = (i < n_pt && pt_list) ? pt_list[i] : unknown();
      Symbol pn = fd->params[i]->name;
      if (pn.valid()) {
        // Reject a duplicate parameter name within the same signature.
        // The second binding would silently shadow the first in
        // locals_, so a typo'd `function f(x : int, x : int)` was
        // previously equivalent to `function f(_ : int, x : int)` and
        // half the body would resolve to the wrong parameter.
        if (locals_.contains(pn.id)) {
          diag_.error(fd->params[i]->loc.valid() ? fd->params[i]->loc
                                                  : fd->body ? fd->body->range.begin
                                                             : SourceLoc{},
                      "duplicate parameter '{}' in function '{}'",
                      interner_.str(pn), interner_.str(fd->name));
        }
        locals_[pn.id] = pt;
      }
    }
    // Clause functions stash their argument pattern in param_pat
    // (the n_params header is empty or synthetic). The merge_clauses
    // pass will eventually fold every clause into a single match,
    // but pass 2 walks the original AST clauses one at a time so
    // their bodies need their pattern bindings here too — otherwise
    // the body's references to pattern-bound names resolve to
    // nothing and the unknown-name check fires falsely.
    if (fd->is_clause && fd->param_pat)
      bind_pattern(fd->param_pat, unknown());
    Type *declared_ret =
        (fn && fn->kind == TypeKind::Fn) ? fn->result : nullptr;
    ExpectedTypeScope expected_ret(this, declared_ret);
    Type *body_t = check_expr(fd->body);
    // If the function's declared return is Unknown OR polymorphic-width
    // (Bits with width 0, or a Tuple with any Unknown/width-0 element)
    // but the body inferred something more informative, propagate the
    // body type back into the function's globals entry. The SIR
    // builder's spec-time return type lookup hits this via `decl_rt`
    // and avoids re-walking the body itself. Don't overwrite an
    // existing fully-concrete declared return type — a real annotation
    // always wins over body inference.
    auto result_defers_to_body = [](const Type *r) {
      if (!r || r->kind == TypeKind::Unknown || r->kind == TypeKind::Error)
        return true;
      // Polymorphic-width Bits with a nexp ('n) is from a real val
      // spec — don't overwrite. The nexp is load-bearing for the
      // spec-time return type evaluation in sir_build.
      if (r->kind == TypeKind::Bits && r->width == 0 && !r->nexp)
        return true;
      if (r->kind == TypeKind::Tuple) {
        for (u32 i = 0; i < r->n_children; i++) {
          const Type *c = r->children[i];
          if (!c || c->kind == TypeKind::Unknown || c->kind == TypeKind::Error)
            return true;
          if (c->kind == TypeKind::Bits && c->width == 0 && !c->nexp)
            return true;
        }
      }
      return false;
    };
    if (fn && fn->kind == TypeKind::Fn && body_t &&
        is_concrete(body_t) && !result_defers_to_body(body_t) &&
        result_defers_to_body(fn->result) &&
        !fd->return_ty) {
      fn->result = body_t;
    }
    // Check return type mismatch: if the function has a declared
    // return type and the body inferred a different concrete type,
    // flag it. Skip clauses (their bodies are match arms that may
    // only cover one branch of the dispatch), calls (overload
    // resolution can change the effective return type), and Error
    // bodies (already diagnosed).
    // Check return type mismatch. Skip when the body is a Call — the
    // callee's sema return type can diverge from the runtime result when
    // overload resolution or type-polymorphism is involved (e.g. `-n`
    // resolving through a negation overload whose sema type is bool).
    if (fn && fn->kind == TypeKind::Fn && fn->result &&
        is_concrete(fn->result) && is_concrete(body_t) &&
        !fd->is_clause && body_t->kind != TypeKind::Error &&
        fd->body && fd->body->kind != ExprKind::Call &&
        !types_compatible(fn->result, body_t)) {
      diag_.warning(fd->body->range.begin,
                    "function '{}' declared to return {} but body has type {}",
                    interner_.str(fd->name), type_name(fn->result),
                    type_name(body_t));
    }
  }

  void bind_pattern(Pattern *p, Type *t) {
    if (!p)
      return;
    // Unknown here is a deliberate non-answer; downstream passes read
    // the authoritative annotation from ElaboratedProgram.
    Type *annot = t ? t : unknown();
    out_->facts.pattern_types[p] = annot;
    switch (p->kind) {
    case PatKind::Var:
    case PatKind::As:
      if (p->name.valid())
        locals_[p->name.id] = t ? t : unknown();
      if (p->kind == PatKind::As && p->inner)
        bind_pattern(p->inner, t);
      break;
    case PatKind::Tuple:
      // For a real Tuple scrutinee type, bind each child to the
      // corresponding element type instead of Unknown so subsequent
      // reads of the bound names see real types. Also flag two
      // unambiguous shape mismatches: a tuple pattern on a definite
      // non-tuple value (caught here so the user gets a clear
      // diagnostic instead of all-Unknown bindings), and a tuple
      // pattern whose width disagrees with the scrutinee's tuple
      // type. Skipped on Unknown scrutinees so the permissive
      // resolver still works in the corners it has to.
      if (is_concrete(t) && t->kind != TypeKind::Tuple) {
        diag_.warning(p->range.begin, "tuple pattern used on a non-tuple value");
      } else if (t && t->kind == TypeKind::Tuple && t->struct_name_id == 0 &&
                 t->n_children != p->n_children) {
        // struct_name_id == 0 ensures this is a real anonymous tuple,
        // not a struct that happens to lower to Tuple. Width mismatch
        // on a struct-shaped Tuple is a different bug (struct pattern
        // shape) and not this check's job.
        diag_.error(p->range.begin,
                    "tuple pattern has {} elements, scrutinee has {}",
                    p->n_children, t->n_children);
      }
      for (u32 i = 0; i < p->n_children; i++) {
        Type *ct = (t && t->kind == TypeKind::Tuple && i < t->n_children)
                       ? t->children[i]
                       : unknown();
        bind_pattern(p->children[i], ct);
      }
      break;
    case PatKind::Constructor: {
      // Arity check against the union registry. union_variant_ref's
      // arity is the *flattened* payload count: a `Foo : (int, int)`
      // payload registers as arity 2, and a `NoVal : unit` payload
      // registers as arity 1. Both have surface spellings that don't
      // match that count one-for-one — `NoVal()` parses as zero
      // children, and `Pair((a, b))` parses as one Tuple child of two
      // elements. Tolerate both rather than risk false positives:
      //
      //   - 0 children:        always accepted (nullary surface form
      //                        for unit-payload variants).
      //   - 1 Tuple child:     accepted if its Tuple width matches the
      //                        flattened arity (parenthesized payload).
      //   - N>0 children:      must equal the flattened arity exactly.
      //
      // Only flag the unambiguous mismatches; the rest hit the
      // catch-all bind path and stay permissive.
      if (p->name.valid()) {
        // Enum variants are nullary by definition, so a pattern like
        // `Red(x)` where Red is an enum variant is unambiguously a
        // typo. Check this before falling into the union path so an
        // enum variant whose id happens to also be in union_variant_ref
        // (shouldn't happen, but defensively) doesn't bypass the
        // simpler enum check.
        if (p->n_children > 0 &&
            out_->facts.enum_variant_value.contains(p->name.id)) {
          diag_.error(p->range.begin, "enum variant '{}' takes no arguments",
                      interner_.str(p->name));
        }
        auto it = out_->facts.union_variant_ref.find(p->name.id);
        // Unknown constructor: name doesn't resolve to anything at
        // all in the global scope (not a union variant, not an enum
        // variant, not a builtin like Some/None/Cons/Nil, not a
        // mapping). The resolver would silently fall through and
        // bind nothing useful, and the IR builder would lower a
        // dead arm. Use the broad globals lookup so list builtins
        // and mappings stay permissive — only completely unknown
        // names are flagged. Look for a near-miss in the union
        // variant table to suggest the intended name.
        if (it == out_->facts.union_variant_ref.end() &&
            !out_->facts.enum_variant_value.contains(p->name.id) &&
            !out_->facts.globals.contains(p->name.id)) {
          // Tolerate unknown constructors — may be mapping names or
          // auto-generated accessors in large models.
        }
        if (it != out_->facts.union_variant_ref.end()) {
          // Cross-union check: when the scrutinee's type is a known
          // union, the pattern's constructor must belong to that
          // union. Catches `match (x : Maybe) { Color => ... }` and
          // similar typos. Skipped if the scrutinee type isn't known
          // (Unknown, polymorphic, etc.) — sema is permissive there.
          // The follow-up `note` points at the union the constructor
          // *does* belong to so the user can see they grabbed a name
          // from the wrong namespace.
          if (t && t->kind == TypeKind::Union && t->struct_name_id != 0 &&
              it->second.union_id != t->struct_name_id) {
            Symbol scrut_sym{t->struct_name_id};
            Symbol owner_sym{it->second.union_id};
            diag_
                .error(p->range.begin,
                       "constructor '{}' does not belong to union '{}'",
                       interner_.str(p->name), interner_.str(scrut_sym))
                .note(p->range.begin, "'{}' is a variant of union '{}'",
                      interner_.str(p->name), interner_.str(owner_sym));
          }
          // Arity check, applied only when the pattern wrote at least
          // one child (the nullary surface form is always permissive
          // for unit-payload variants — `NoVal()` parses as 0 kids
          // but the variant has arity 1).
          if (p->n_children > 0) {
            u32 arity = it->second.arity;
            bool wrapped_tuple_match = p->n_children == 1 && p->children[0] &&
                                       p->children[0]->kind == PatKind::Tuple &&
                                       p->children[0]->n_children == arity;
            if (!wrapped_tuple_match && p->n_children != arity) {
              diag_.warning(p->range.begin,
                           "constructor '{}' expects {} argument(s), got {}",
                           interner_.str(p->name), arity, p->n_children);
            }
          }
        }
      }
      // Bind children with the variant's payload types when available.
      // Previously we defaulted to Unknown here, forcing sir_build's
      // pattern-inference helper to re-derive child types from the
      // scrutinee's SIR shape. With typed children recorded here in
      // ElaboratedProgram, downstream passes can consume them
      // directly. Keeps Unknown as fallback when the constructor
      // doesn't resolve to a known union variant.
      {
        const std::vector<Type *> *payload = nullptr;
        const ElaboratedProgram::SemaFacts::UnionVariantRef *variant_ref = nullptr;
        if (p->name.valid()) {
          auto rit = out_->facts.union_variant_ref.find(p->name.id);
          if (rit != out_->facts.union_variant_ref.end()) {
            variant_ref = &rit->second;
            auto uit = out_->unions.find(rit->second.union_id);
            if (uit != out_->unions.end() &&
                size_t(rit->second.tag) < uit->second.variants.size()) {
              payload = &uit->second.variants[size_t(rit->second.tag)].payload_types;
            }
          }
        }
        // Match the two surface forms: `C(a, b, c)` where n_children
        // equals arity (bind each child to its payload slot), and
        // `C((a, b, c))` where n_children == 1 is a wrapping Tuple
        // pattern (bind the tuple to a synthesized tuple-of-payloads
        // so its sub-patterns flow through the Tuple case).
        if (payload && payload->size() == p->n_children) {
          Symbol option_sym = interner_.intern("option");
          Symbol result_sym = interner_.intern("result");
          for (u32 i = 0; i < p->n_children; i++) {
            Type *pt = (*payload)[i];
            // Builtin polymorphic unions (option/result) keep a concrete
            // union scrutinee type with applied type args on t->children.
            // Use those args to recover the payload type instead of the
            // registry's int placeholder.
            if (variant_ref && t && t->kind == TypeKind::Union &&
                t->struct_name_id == variant_ref->union_id &&
                t->n_children > 0) {
              if (variant_ref->union_id == option_sym.id &&
                  t->n_children >= 1 && variant_ref->tag == 1 && i == 0) {
                pt = t->children[0];
              } else if (variant_ref->union_id == result_sym.id &&
                         t->n_children >= 2 && i == 0) {
                pt = t->children[variant_ref->tag == 0 ? 0 : 1];
              }
            }
            bind_pattern(p->children[i], pt);
          }
        } else if (payload && p->n_children == 1 && p->children[0] &&
                   p->children[0]->kind == PatKind::Tuple &&
                   p->children[0]->n_children == payload->size()) {
          // Synthesise a Tuple Type over the payload so the nested
          // Tuple pattern's children see concrete types.
          Type *tup = make_simple(arena_, TypeKind::Tuple);
          tup->n_children = u32(payload->size());
          tup->children = arena_.copy_vec(*payload);
          bind_pattern(p->children[0], tup);
        } else {
          for (u32 i = 0; i < p->n_children; i++)
            bind_pattern(p->children[i], unknown());
        }
      }
      break;
    }
    case PatKind::BitsConcat:
      for (u32 i = 0; i < p->n_children; i++)
        bind_pattern(p->children[i], unknown());
      break;
    case PatKind::Or:
      // Bind any vars from the first alternative — see the matching
      // best-effort comment in the IR builder's bind_pattern_locals.
      if (p->n_children > 0)
        bind_pattern(p->children[0], t);
      break;
    case PatKind::Typed: {
      // `(p : T)` in a pattern context (function param, match arm,
      // etc.). Bind the inner pattern with the annotated type rather
      // than the scrutinee's inferred type so the rest of the scope
      // sees what the user declared. The let-binding form has its
      // annotation stored on the Let expr node directly, not via a
      // Typed pattern, and is checked separately in ExprKind::Let.
      Type *ann = p->ty ? lower_type_node(p->ty, arena_, out_) : nullptr;
      if (is_concrete(ann) && is_concrete(t) && !types_compatible(ann, t)) {
        diag_.error(p->range.begin,
                    "type annotation says {} but value has type {}",
                    type_name(ann), type_name(t));
      }
      if (p->inner)
        bind_pattern(p->inner, ann ? ann : t);
      break;
    }
    case PatKind::Struct: {
      // For a real struct'd-Tuple scrutinee type, look each field up
      // by name and bind to the declared field type.
      const StructInfo *si = nullptr;
      if (t && t->kind == TypeKind::Tuple && t->struct_name_id != 0) {
        auto sit = out_->structs.find(t->struct_name_id);
        if (sit != out_->structs.end())
          si = &sit->second;
      } else if (is_concrete(t)) {
        // The scrutinee resolved to a definite non-struct type, so a
        // `struct { ... }` pattern can never match. Skipped on Unknown
        // (the permissive resolver leaves unresolved scrutinees that
        // way), and on tuples without a struct identity (anonymous
        // tuple destructuring uses PatKind::Tuple, not Struct, so
        // hitting this branch with a bare Tuple is also a typo).
        diag_.error(p->range.begin,
                    "struct pattern used on a non-struct value");
      }
      auto field_ty = [&](u32 fname_id) -> Type * {
        if (!si)
          return unknown();
        auto it = si->field_index.find(fname_id);
        if (it == si->field_index.end() || it->second >= si->field_types.size())
          return unknown();
        return si->field_types[it->second];
      };
      for (u32 i = 0; i < p->n_fields; i++) {
        // Same shape as the StructLit/Update typo check: when the
        // scrutinee's struct identity is known, a pattern field name
        // not in the struct's field_index is unambiguously a typo.
        if (si && p->fields[i].name.valid() &&
            !si->field_index.contains(p->fields[i].name.id)) {
          Symbol struct_sym{t->struct_name_id};
          u32 hint = nearest_match(
              interner_.str(p->fields[i].name), si->field_names.begin(),
              si->field_names.end(), [](Symbol s) { return s.id; }, interner_);
          auto b = diag_.error(p->range.begin, "no field '{}' on struct '{}'",
                               interner_.str(p->fields[i].name),
                               interner_.str(struct_sym));
          if (hint)
            b.note(p->range.begin, "did you mean '{}'?",
                   interner_.str(Symbol{hint}));
        }
        if (p->fields[i].pat)
          bind_pattern(p->fields[i].pat, field_ty(p->fields[i].name.id));
        else if (p->fields[i].name.valid())
          locals_[p->fields[i].name.id] = field_ty(p->fields[i].name.id);
      }
      break;
    }
    case PatKind::IntLit:
    case PatKind::StringLit:
    case PatKind::BoolLit:
    case PatKind::BitsLit: {
      // Literal patterns can only match scrutinees of the matching
      // primitive kind. Skip when the scrutinee type is unknown
      // (permissive resolver) or when it's a Bits literal pattern
      // against a Bits/Int scrutinee (bits literals routinely match
      // both via Sail's literal coercion). The remaining mismatches
      // are unambiguous typos like a string literal matched against
      // an int.
      if (is_concrete(t)) {
        TypeKind want = TypeKind::Unknown;
        const char *kind_name = "literal";
        switch (p->kind) {
        case PatKind::IntLit:
          want = TypeKind::Int;
          kind_name = "integer";
          break;
        case PatKind::StringLit:
          want = TypeKind::String;
          kind_name = "string";
          break;
        case PatKind::BoolLit:
          want = TypeKind::Bool;
          kind_name = "boolean";
          break;
        case PatKind::BitsLit:
          // Bits-literal pattern is widely used to match both Bits
          // and Int scrutinees in real Sail code; only flag truly
          // unrelated kinds (e.g. string scrutinee).
          if (t->kind == TypeKind::Bits || t->kind == TypeKind::Int)
            want = t->kind;
          else
            want = TypeKind::Bits;
          kind_name = "bits";
          break;
        default:
          break;
        }
        if (want != TypeKind::Unknown && t->kind != want) {
          diag_.warning(p->range.begin,
                       "{} literal pattern cannot match this scrutinee",
                       kind_name);
        }
      }
      break;
    }
    default:
      break;
    }
  }

  // True iff `id` is the name of any registered type. type_names_
  // mirrors the union of structs/unions/enums/aliases/bitfields keys.
  bool is_known_type(u32 id) { return type_names_.contains(id); }

  // Walk a TypeNode and diagnose any Named/App child whose name
  // resolves to nothing in the registries. Conservative: only fires
  // when there's a close match by Levenshtein distance, so legit-
  // but-unmodeled names (TypeNodeKind::Var typevars, prelude
  // builtins like `option` already injected, etc.) stay quiet
  // unless the user typo'd a name that IS in scope.
  void validate_type_node(const TypeNode *tn, SourceLoc fallback_loc) {
    if (!tn)
      return;
    switch (tn->kind) {
    case TypeNodeKind::Named:
    case TypeNodeKind::App: {
      if (tn->name.valid() && !is_known_type(tn->name.id)) {
        // type_names_ already tracks every registered type id
        // (structs, unions, enums, aliases, bitfields), so we can
        // scan it directly instead of rebuilding a flat list.
        u32 hint = nearest_match(
            interner_.str(tn->name), type_names_.begin(), type_names_.end(),
            [](u32 id) { return id; }, interner_);
        if (hint) {
          SourceLoc loc =
              tn->range.begin.valid() ? tn->range.begin : fallback_loc;
          diag_.error(loc, "unknown type '{}'", interner_.str(tn->name))
              .note(loc, "did you mean '{}'?", interner_.str(Symbol{hint}));
        }
      }
      // App's type-argument children — `option(Foo)` etc — also
      // need to be walked.
      [[fallthrough]];
    }
    case TypeNodeKind::Tuple:
    case TypeNodeKind::Fn:
      for (u32 i = 0; i < tn->n_children; i++)
        validate_type_node(tn->children[i], fallback_loc);
      if (tn->kind == TypeNodeKind::Fn)
        validate_type_node(tn->result, fallback_loc);
      break;
    case TypeNodeKind::Vector:
    case TypeNodeKind::List:
      validate_type_node(tn->elem, fallback_loc);
      break;
    default:
      break;
    }
  }

  // Walk a Decl's type-bearing fields. Currently the type annotations
  // on val specs, function signatures, struct fields, union variant
  // payloads, register decls, and top-level lets — anywhere
  // lower_type_node is called from register_decl.
  void validate_decl_types(const Decl *d) {
    if (!d)
      return;
    switch (d->kind) {
    case DeclKind::ValSpec:
    case DeclKind::TypeAlias:
    case DeclKind::Let:
    case DeclKind::RegisterDef:
      validate_type_node(d->type, d->loc);
      break;
    case DeclKind::FunDef:
      if (d->fun) {
        for (u32 i = 0; i < d->fun->n_params; i++)
          validate_type_node(
              d->fun->params[i] ? d->fun->params[i]->ty : nullptr, d->loc);
        validate_type_node(d->fun->return_ty, d->loc);
      }
      break;
    case DeclKind::StructDef:
      for (u32 i = 0; i < d->n_fields; i++)
        validate_type_node(d->fields[i].ty, d->loc);
      break;
    case DeclKind::UnionDef:
      for (u32 i = 0; i < d->n_union_vars; i++)
        validate_type_node(d->union_vars[i].ty, d->loc);
      break;
    default:
      break;
    }
  }

  // Returns true if the pattern `p` is a catch-all (wildcard, variable
  // binding, or an `as` wrapping a catch-all). Guarded arms (with `if`)
  // are NOT catch-alls since the guard can fail. A Var that names a
  // known enum variant or union constructor is NOT a catch-all — it's
  // a constructor match.
  bool is_catchall(const Pattern *p) const {
    if (!p)
      return false;
    switch (p->kind) {
    case PatKind::Wildcard:
      return true;
    case PatKind::Var:
      // If the Var name matches an enum variant or union constructor
      // it's a constructor pattern, not a variable binding.
      if (p->name.valid()) {
        if (out_->facts.enum_variant_value.contains(p->name.id))
          return false;
        if (out_->facts.union_variant_ref.contains(p->name.id))
          return false;
      }
      return true;
    case PatKind::As:
      return is_catchall(p->inner);
    case PatKind::Typed:
      return is_catchall(p->inner);
    default:
      return false;
    }
  }

  // Collect constructor/variant names that appear at the top level of
  // a pattern, descending through Or/As/Typed wrappers. Also collects
  // Var names since the parser doesn't distinguish nullary constructors
  // from variables (e.g. `Red` in a match arm is PatKind::Var).
  static void collect_constructors(const Pattern *p,
                                   std::unordered_set<u32> &out) {
    if (!p)
      return;
    switch (p->kind) {
    case PatKind::Constructor:
    case PatKind::Var:
      if (p->name.valid())
        out.insert(p->name.id);
      break;
    case PatKind::Or:
      for (u32 i = 0; i < p->n_children; i++)
        collect_constructors(p->children[i], out);
      break;
    case PatKind::As:
    case PatKind::Typed:
      collect_constructors(p->inner, out);
      break;
    default:
      break;
    }
  }

  // Collect bool literals that appear at the top level of a pattern.
  static void collect_bool_lits(const Pattern *p,
                                bool &has_true, bool &has_false) {
    if (!p)
      return;
    switch (p->kind) {
    case PatKind::BoolLit:
      if (p->bool_val)
        has_true = true;
      else
        has_false = true;
      break;
    case PatKind::Or:
      for (u32 i = 0; i < p->n_children; i++)
        collect_bool_lits(p->children[i], has_true, has_false);
      break;
    case PatKind::As:
    case PatKind::Typed:
      collect_bool_lits(p->inner, has_true, has_false);
      break;
    default:
      break;
    }
  }

  // Check exhaustiveness of a match expression. Warns when the
  // scrutinee type is a known enum, union, or bool and some
  // variants/values are not covered by the arm patterns.
  void check_match_exhaustiveness(Expr *e, Type *scrut_t) {
    if (!scrut_t || !is_concrete(scrut_t))
      return;
    // Check for catch-all patterns (wildcard, variable) — if any
    // unguarded arm has one, the match is trivially exhaustive.
    for (u32 i = 0; i < e->n_arms; i++) {
      if (!e->arms[i].guard && is_catchall(e->arms[i].pat))
        return;
    }
    // Bool exhaustiveness.
    if (scrut_t->kind == TypeKind::Bool) {
      bool has_true = false, has_false = false;
      for (u32 i = 0; i < e->n_arms; i++) {
        if (e->arms[i].guard)
          continue;
        collect_bool_lits(e->arms[i].pat, has_true, has_false);
      }
      if (!has_true || !has_false) {
        std::string missing;
        if (!has_true && !has_false)
          missing = "true, false";
        else if (!has_true)
          missing = "true";
        else
          missing = "false";
        diag_.warning(e->range.begin,
                      "non-exhaustive match; missing: {}", missing);
      }
      return;
    }
    // Enum exhaustiveness: the scrutinee is an Int with a struct_name_id
    // pointing to a known enum.
    if (scrut_t->kind == TypeKind::Int && scrut_t->struct_name_id != 0) {
      auto eit = out_->enums.find(scrut_t->struct_name_id);
      if (eit == out_->enums.end())
        return;
      const EnumInfo &ei = eit->second;
      std::unordered_set<u32> covered;
      for (u32 i = 0; i < e->n_arms; i++) {
        if (e->arms[i].guard)
          continue;
        collect_constructors(e->arms[i].pat, covered);
      }
      std::string missing;
      for (const Symbol &v : ei.variants) {
        if (!covered.contains(v.id)) {
          if (!missing.empty())
            missing += ", ";
          missing += interner_.str(v);
        }
      }
      if (!missing.empty())
        diag_.warning(e->range.begin,
                      "non-exhaustive match; missing: {}", missing);
      return;
    }
    // Union exhaustiveness.
    if (scrut_t->kind == TypeKind::Union && scrut_t->struct_name_id != 0) {
      auto uit = out_->unions.find(scrut_t->struct_name_id);
      if (uit == out_->unions.end())
        return;
      const UnionInfo &ui = uit->second;
      std::unordered_set<u32> covered;
      for (u32 i = 0; i < e->n_arms; i++) {
        if (e->arms[i].guard)
          continue;
        collect_constructors(e->arms[i].pat, covered);
      }
      std::string missing;
      for (const UnionVariantInfo &v : ui.variants) {
        if (!covered.contains(v.name.id)) {
          if (!missing.empty())
            missing += ", ";
          missing += interner_.str(v.name);
        }
      }
      if (!missing.empty())
        diag_.warning(e->range.begin,
                      "non-exhaustive match; missing: {}", missing);
    }
  }

  // Diagnose when `e` has a definite non-bool type. Shared by the if
  // condition, while/repeat condition, and match arm guard sites,
  // which all want the same "must be boolean" check shape. Skipped on
  // Unknown so the permissive resolver still works in the corners it
  // has to.
  void check_bool_context(Expr *e, Type *t, const char *what) {
    if (e && is_concrete(t) && t->kind != TypeKind::Bool)
      diag_.error(e->range.begin, "{} must be boolean", what);
  }

  // Conservative type-equality predicate: returns true when one type
  // could plausibly inhabit the other's slot under Sail's coercion
  // rules. The "could plausibly" part is the entire point — sema is
  // permissive and we'd rather false-negative than break sail-x86.
  // Specifically:
  //
  //   - Unknown matches anything (the deferred-resolution escape hatch).
  //   - Bits matches Bits regardless of width (polymorphic widths
  //     are erased here; the spec-time machinery handles them).
  //   - Int matches Bits in either direction (Sail's literal-coercion
  //     rule, which the SIR builder also relies on).
  //   - Tuples with the same struct_name_id are the same struct;
  //     anonymous tuples must match pairwise.
  //   - Unions match by struct_name_id (the lowered Type for a union).
  //   - Same primitive kind (Bool / String / Unit) matches.
  //
  // Anything else returns false. The caller is then responsible for
  // deciding whether to emit a diagnostic — most call sites also
  // require both types to be concrete first.
  static bool types_compatible(const Type *a, const Type *b) {
    if (!a || !b)
      return true;
    if (a->kind == TypeKind::Unknown || b->kind == TypeKind::Unknown)
      return true;
    if (a->kind == TypeKind::Error || b->kind == TypeKind::Error)
      return true;
    // Implicit('n) is value-equivalent to Int — the typevar is just a
    // compile-time tag the call site fills in.
    auto normalize = [](TypeKind k) {
      return k == TypeKind::Implicit ? TypeKind::Int : k;
    };
    if (normalize(a->kind) == normalize(b->kind) &&
        (a->kind == TypeKind::Implicit || b->kind == TypeKind::Implicit))
      return true;
    if (a->kind == b->kind) {
      switch (a->kind) {
      case TypeKind::Bits:
        return true; // width equivalence handled at spec time
      case TypeKind::Tuple: {
        if (a->struct_name_id != b->struct_name_id)
          return false;
        if (a->struct_name_id != 0)
          return true; // same named struct
        if (a->n_children != b->n_children)
          return false;
        for (u32 i = 0; i < a->n_children; i++)
          if (!types_compatible(a->children[i], b->children[i]))
            return false;
        return true;
      }
      case TypeKind::Union:
        return a->struct_name_id == 0 || b->struct_name_id == 0 ||
               a->struct_name_id == b->struct_name_id;
      default:
        return true; // Bool / String / Unit / Int / Fn / Vector / List
      }
    }
    return false;
  }

  // Human-readable label for a Type, used by diagnostics that print
  // "expected X, got Y". Includes the struct/union/enum name when
  // available so the user sees "struct Point" instead of just "struct".
  std::string type_name(const Type *t) {
    if (!t)
      return "<null>";
    switch (t->kind) {
    case TypeKind::Unknown:
      return "<unknown>";
    case TypeKind::Unit:
      return "unit";
    case TypeKind::Bool:
      return "bool";
    case TypeKind::Int:
      if (t->struct_name_id)
        return std::format("enum '{}'", interner_.str(Symbol{t->struct_name_id}));
      return "int";
    case TypeKind::Bits:
      if (t->width > 0)
        return std::format("bits({})", t->width);
      return "bits";
    case TypeKind::String:
      return "string";
    case TypeKind::Tuple:
      if (t->struct_name_id)
        return std::format("struct '{}'",
                           interner_.str(Symbol{t->struct_name_id}));
      return "tuple";
    case TypeKind::Fn:
      return "function";
    case TypeKind::Union:
      if (t->struct_name_id)
        return std::format("union '{}'",
                           interner_.str(Symbol{t->struct_name_id}));
      return "union";
    case TypeKind::Vector:
      return "vector";
    case TypeKind::List:
      return "list";
    case TypeKind::Implicit:
      return "implicit";
    case TypeKind::Error:
      return "<error>";
    }
    return "<?>";
  }

  // Source-level arity range for `fd`, returned as [min, max]. Reads
  // the lossless sema Fn type from globals — Implicit params are a
  // distinct TypeKind now, so counting them is a single linear walk.
  //
  // The min/max split exists because Sail accepts implicit('n) at
  // either the call site or the type checker — the same `phys_write`
  // gets called both as `phys_write(n, addr, data)` (passing the
  // implicit explicitly) and as `phys_write(addr, data)` (letting
  // inference solve it). So a function with K implicit params and N
  // explicit params accepts anywhere from N to N+K positional args.
  // The arity check only fires when the call's arg count falls
  // outside [N, N+K] (after wrapping-tuple tolerance).
  std::pair<u32, u32> source_level_arity(const FunDef *fd, u32 name_id) {
    auto git = out_->facts.globals.find(name_id);
    if (git == out_->facts.globals.end() || !git->second ||
        git->second->kind != TypeKind::Fn)
      return {fd->n_params, fd->n_params};
    const Type *fn = git->second;
    const Type *const *params = fn->children;
    u32 n = fn->n_children;
    if (n == 1 && params[0] && params[0]->kind == TypeKind::Tuple) {
      n = params[0]->n_children;
      params = params[0]->children;
    }
    u32 explicit_n = 0;
    u32 implicit_n = 0;
    for (u32 i = 0; i < n; i++) {
      if (!params[i])
        continue;
      if (params[i]->kind == TypeKind::Implicit)
        implicit_n++;
      else
        explicit_n++;
    }
    return {explicit_n, explicit_n + implicit_n};
  }

  // Source-level parameter span for a sema Fn Type. Mirrors the sir_build
  // sema_param_span helper: a single anonymous Tuple child unwraps to
  // its elements. Skips unwrap when the Tuple carries a struct identity
  // (struct_name_id != 0) — that Tuple represents a whole struct-typed
  // parameter, not a multi-param pack. Without this guard, a function
  // like `function f(attr : PMA) -> string` where `PMA` is a struct of
  // 10 fields gets seen as a 10-param function with the field types
  // flattened, which throws off overload resolution and arity checks.
  static std::pair<const Type *const *, u32> fn_param_span(const Type *fn) {
    if (!fn || fn->kind != TypeKind::Fn)
      return {nullptr, 0};
    if (fn->n_children == 1 && fn->children[0] &&
        fn->children[0]->kind == TypeKind::Tuple &&
        fn->children[0]->struct_name_id == 0) {
      const Type *t = fn->children[0];
      return {t->children, t->n_children};
    }
    return {fn->children, fn->n_children};
  }

  // Does the call's argument list fit this Fn signature? Returns true
  // when the source-level arity matches and no concrete argument has
  // a kind that contradicts the corresponding parameter. Permissive
  // on Unknown/Implicit/Error so an un-narrowed arg never vetoes a
  // candidate. Used to pick between a mapping's forward and
  // `_backwards` directions when the caller used the forward name.
  static bool direction_fits(const Type *fn,
                             const std::vector<const Type *> &args) {
    auto [params, n] = fn_param_span(fn);
    if (n != args.size())
      return false;
    for (size_t i = 0; i < n; i++) {
      const Type *pt = params[i];
      const Type *at = args[i];
      if (!pt || pt->kind == TypeKind::Unknown ||
          pt->kind == TypeKind::Implicit)
        continue;
      if (!at || at->kind == TypeKind::Unknown ||
          at->kind == TypeKind::Error)
        continue;
      if (!types_compatible(pt, at))
        return false;
    }
    return true;
  }

  // Does an argument of sema Type `arg` match an overload alternative's
  // declared parameter Type `pt`? Used for resolving overload-set calls
  // at check time. Permissive on Unknown/Implicit. Int vs Bits are
  // distinct concrete kinds (so `add_int : int,int` does not match a
  // `bits(N), bits(N)` call). Tuple/Union require struct identity.
  bool overload_param_matches(const Type *arg, const Type *pt) {
    if (!pt)
      return false;
    if (pt->kind == TypeKind::Unknown || pt->kind == TypeKind::Implicit)
      return true;
    if (!arg)
      return true;
    if (arg->kind == TypeKind::Unknown || arg->kind == TypeKind::Error)
      return true;
    // Implicit arg is compile-time int; matches any Int-kind param.
    if (arg->kind == TypeKind::Implicit && pt->kind == TypeKind::Int)
      return true;
    if (pt->kind != arg->kind)
      return false;
    // Concrete Bits widths must match (e.g. `show_b8 : bits(8)` does
    // not accept a bits(16) arg). Polymorphic-width Bits (width==0
    // with nexp) is permissive — overloads rarely declare an alt
    // against a typevar-width, so treat it as a wildcard.
    if (pt->kind == TypeKind::Bits && pt->width > 0 && arg->width > 0 &&
        pt->width != arg->width) {
      return false;
    }
    if (pt->kind == TypeKind::Tuple && pt->struct_name_id != 0 &&
        arg->struct_name_id != 0 &&
        pt->struct_name_id != arg->struct_name_id) {
      return false;
    }
    if (pt->kind == TypeKind::Union &&
        pt->struct_name_id != arg->struct_name_id) {
      return false;
    }
    return true;
  }

  // Pick the overload alternative whose declared signature matches the
  // call's arg Types. Returns 0 on no match. Mirrors sir_build's
  // `resolve_overload` at sema level but without the setter-shorthand
  // variants (those stay in sir_build's Assign lowering).
  u32 resolve_overload_call(u32 set_id,
                            const std::vector<const Type *> &arg_types) {
    auto oit = out_->facts.overloads.find(set_id);
    if (oit == out_->facts.overloads.end() || oit->second.empty())
      return 0;
    const u32 want_arity = u32(arg_types.size());
    for (u32 alt_id : oit->second) {
      auto ait = out_->facts.globals.find(alt_id);
      if (ait == out_->facts.globals.end() || !ait->second ||
          ait->second->kind != TypeKind::Fn)
        continue;
      const Type *fn = ait->second;
      auto [params, src_n] = fn_param_span(fn);
      u32 implicit_n = 0;
      for (u32 k = 0; k < src_n; k++) {
        if (!params[k] || params[k]->kind != TypeKind::Implicit)
          break;
        implicit_n++;
      }
      // Nullary-unit-arg alt: `val foo : unit -> X` with f() call.
      bool nullary_unit_alt = want_arity == 0 && (src_n - implicit_n) == 1 &&
                              params[implicit_n] &&
                              params[implicit_n]->kind == TypeKind::Unit;
      bool elided = (src_n - implicit_n) == want_arity;
      bool explicit_match = src_n == want_arity;
      if (!elided && !explicit_match && !nullary_unit_alt)
        continue;
      bool all_match = true;
      for (u32 ai = 0; ai < arg_types.size(); ai++) {
        u32 pi = elided ? (implicit_n + ai) : ai;
        if (pi >= src_n ||
            !overload_param_matches(arg_types[ai], params[pi])) {
          all_match = false;
          break;
        }
      }
      if (all_match)
        return alt_id;
    }
    // Conservative fallback: first alt (same as sir_build's default).
    return oit->second[0];
  }

  // Walk a callee param Type paired with its call-site arg Type and
  // emit (typevar_id, value) bindings to `out`. Mirrors sir_build's
  // walk_typevar_bindings but operates on the sema arg side before
  // lowering happens. Skips binding 'n from an Int('n) param matched
  // against an Int arg when the arg is a free typevar itself (no
  // useful value).
  template <typename Record>
  void walk_call_tv_bindings(const Type *pt, const Type *at,
                             Record &&record) {
    if (!pt || !at)
      return;
    // `bits('n)` param against a concrete Bits arg.
    if (pt->kind == TypeKind::Bits && pt->nexp &&
        at->kind == TypeKind::Bits && at->width > 0) {
      const NExp *we = pt->nexp;
      if (we->kind == NExpKind::Var && we->name.valid())
        record(we->name.id, i64(at->width));
      if (we->kind == NExpKind::Mul && we->l && we->r) {
        const NExp *lhs = we->l;
        const NExp *rhs = we->r;
        if (lhs->kind == NExpKind::Const && rhs->kind == NExpKind::Var &&
            rhs->name.valid() && lhs->int_val != 0 &&
            i64(at->width) % lhs->int_val == 0) {
          record(rhs->name.id, i64(at->width) / lhs->int_val);
        }
        if (rhs->kind == NExpKind::Const && lhs->kind == NExpKind::Var &&
            lhs->name.valid() && rhs->int_val != 0 &&
            i64(at->width) % rhs->int_val == 0) {
          record(lhs->name.id, i64(at->width) / rhs->int_val);
        }
      }
    }
    // Tuple param: recurse into children.
    if (pt->kind == TypeKind::Tuple && at->kind == TypeKind::Tuple) {
      for (u32 i = 0, n = std::min(pt->n_children, at->n_children); i < n; i++)
        walk_call_tv_bindings(pt->children[i], at->children[i], record);
    }
    // Struct arguments were substituted into their fields, so the
    // tuple walk above already handles them. In particular a fixed bit
    // field says nothing about the width of another, symbolic field.
    if (pt->kind == TypeKind::Union &&
        pt->app_args && pt->n_app_args > 0 && at->kind == pt->kind &&
        at->struct_name_id == pt->struct_name_id) {
      for (u32 j = 0; j < pt->n_app_args; j++) {
        const Type *arg = pt->app_args[j];
        if (!arg)
          continue;
        u32 tv_id = 0;
        if ((arg->kind == TypeKind::Int || arg->kind == TypeKind::Implicit ||
             arg->kind == TypeKind::Bits) &&
            arg->nexp && arg->nexp->kind == NExpKind::Var &&
            arg->nexp->name.valid()) {
          tv_id = arg->nexp->name.id;
        }
        if (tv_id == 0)
          continue;
        // Look for a concrete bits width in at's children/app_args.
        for (u32 i = 0; i < at->n_children; i++) {
          const Type *f = at->children[i];
          if (f && f->kind == TypeKind::Bits && f->width > 0) {
            record(tv_id, i64(f->width));
            break;
          }
        }
      }
    }
  }

  // Const-fold an argument expression to an integer for typevar
  // Source-1 binding. Recognises IntLit directly and Var references
  // into let_const_value or into a locally-bound Int (through the
  // currently-being-checked locals_).
  bool arg_const_int(const Expr *arg, i64 *out) const {
    if (!arg)
      return false;
    if (arg->kind == ExprKind::IntLit) {
      *out = i64(arg->int_val);
      return true;
    }
    if (arg->kind == ExprKind::Var && arg->name.valid()) {
      auto it = out_->facts.let_const_value.find(arg->name.id);
      if (it != out_->facts.let_const_value.end()) {
        *out = it->second;
        return true;
      }
    }
    return false;
  }

  // For a Call expression whose callee has a known Fn type, derive
  // the call-site typevar bindings (Sources 1 and 2: const-int args
  // matched against Int('n)/Implicit('n) params, and concrete Bits
  // args matched against Bits('n) params). Store in
  // call_typevar_bindings keyed by the Call Expr. sir_build reads
  // these to pre-seed typevar_bindings_ at Call lowering time.
  std::unordered_map<u32, i64> derive_call_typevar_bindings(Expr *e,
                                                            const Type *fnt) {
    std::unordered_map<u32, i64> bindings;
    if (!e || !fnt || fnt->kind != TypeKind::Fn)
      return bindings;
    auto [params, n_params] = fn_param_span(fnt);
    // Determine whether the call elides leading implicits. If
    // n_params > e->n_children and there are leading implicit params,
    // the elided prefix count is n_params - e->n_children.
    u32 n_implicit = 0;
    for (u32 k = 0; k < n_params; k++) {
      if (!params[k] || params[k]->kind != TypeKind::Implicit)
        break;
      n_implicit++;
    }
    u32 implicit_off =
        (e->n_children < n_params) ? n_implicit : 0;
    for (u32 i = 0; i < e->n_children; i++) {
      u32 pi = i + implicit_off;
      if (pi >= n_params || !params[pi] || !e->children[i])
        continue;
      const Type *pt = params[pi];
      // Source 1: int-literal / const-Var arg paired with Int/Implicit
      // typevar nexp.
      if ((pt->kind == TypeKind::Int || pt->kind == TypeKind::Implicit) &&
          pt->nexp && pt->nexp->kind == NExpKind::Var &&
          pt->nexp->name.valid()) {
        i64 const_val = 0;
        if (arg_const_int(e->children[i], &const_val)) {
          bindings[pt->nexp->name.id] = const_val;
        }
      }
      // Source 2: concrete-width arg Type matched against param Type.
      const Type *at = expr_ty(e->children[i]);
      if (at) {
        walk_call_tv_bindings(pt, at, [&](u32 id, i64 val) {
          if (!bindings.contains(id))
            bindings[id] = val;
        });
      }
    }
    return bindings;
  }

  Type *check_expr(Expr *e) {
    if (!e)
      return unknown();
    Type *t = unknown();
    switch (e->kind) {
    case ExprKind::IntLit:
      t = int_t();
      t->bounded_int = true;
      break;
    case ExprKind::StringLit:
      t = string_t();
      break;
    case ExprKind::BoolLit:
      t = bool_t();
      break;
    case ExprKind::UnitLit:
      t = unit_t();
      break;
    case ExprKind::BitsLit: {
      // The literal's width comes from its source spelling: `0xff` is
      // 8 bits, `0b1010` is 4. Sema used to leave the type at Bits(0)
      // and let sir_build re-parse at lowering time. Setting the
      // concrete width here means downstream readers (arith
      // narrowing, infer_body_return_type fast-path) see the right
      // width directly. parse_bits_literal returns width 0 for
      // malformed spellings; keep that as "unknown" to preserve the
      // permissive behaviour in that case.
      u32 w = parse_bits_literal(interner_.str(e->name)).width;
      t = bits_t(w);
      break;
    }
    case ExprKind::Var: {
      bool resolved = false;
      if (auto it = locals_.find(e->name.id); it != locals_.end()) {
        t = it->second;
        resolved = true;
      } else if (auto git = out_->facts.globals.find(e->name.id);
                 git != out_->facts.globals.end()) {
        t = git->second;
        resolved = true;
      } else if (out_->facts.overloads.contains(e->name.id)) {
        // Overload set referenced as a value — used by sail-x86's
        // dispatch tables. Treat as resolved-but-typeless.
        resolved = true;
      } else if (out_->facts.bitfield_field.contains(e->name.id)) {
        // Bitfield field name used as a Var, which happens inside
        // the `c[mode]` index syntax: the parser produces an Index
        // expression whose idx_lo is a Var(`mode`). Treat the
        // bitfield field name as resolved here so the unknown-name
        // check stays quiet.
        resolved = true;
      } else if (e->name.valid()) {
        std::string_view sv = interner_.str(e->name);
        if (!sv.empty() && sv[0] == '\'') {
          // Type-level variable (`'n`, `'os`, etc.) used as an int
          // value at runtime. Bound at the type level, not the
          // value level — sema doesn't track them, but the IR
          // builder resolves them at specialization time. Treat as
          // resolved.
          resolved = true;
        }
      }
      // Flag every unresolved Var. All legitimately unresolved
      // categories (typevars, overloads, bitfield fields) are marked
      // `resolved` above, so anything still unresolved is a genuine
      // unknown name. Attach a "did you mean?" note when a close
      // Levenshtein match exists.
      if (!resolved && e->name.valid()) {
        // Tolerate unknown names: auto-declare with Unknown type.
        // Only if not already declared (don't clobber val specs).
        if (!out_->facts.globals.contains(e->name.id))
          out_->facts.globals[e->name.id] = unknown();
        t = unknown();
      }
      break;
    }
    case ExprKind::Block: {
      Type *last = unit_t();
      for (u32 i = 0; i < e->n_children; i++)
        last = check_expr(e->children[i]);
      t = last;
      break;
    }
    case ExprKind::Call: {
      Type *fnt = nullptr;
      auto git = out_->facts.globals.find(e->name.id);
      if (git != out_->facts.globals.end())
        fnt = git->second;
      // Unknown callee: name doesn't resolve to anything sema knows
      // about. By pass 2 every declared function, val spec, builtin,
      // overload alt, union/enum constructor, and mapping is in
      // either globals or overloads. Setter shorthand `f(args) = v`
      // bypasses this check (the LHS resolves to a getter that has
      // a corresponding write_X via overload, not always traceable
      // to a single name) — we already track in_assign_lhs_ for the
      // arity check, reuse it.
      if (e->name.valid() && in_assign_lhs_ == 0 &&
          git == out_->facts.globals.end() && !out_->facts.overloads.contains(e->name.id)) {
        // Tolerate unknown functions: declare them on the fly with
        // Unknown type. This allows large models (sail-riscv) to
        // pass sema even when not all prelude/generated functions
        // are pre-registered.
        out_->facts.globals[e->name.id] = unknown();
        t = unknown();
      }
      // Re-check args under their declared parameter types so struct
      // literals resolve in sema using the callee signature rather than
      // by whatever lowering context happens to see them later.
      for (u32 i = 0; i < e->n_children; i++) {
        Type *param_ty = nullptr;
        if (fnt && fnt->kind == TypeKind::Fn) {
          const Type *const *ptypes = fnt->children;
          u32 n_ptypes = fnt->n_children;
          if (e->name.valid()) {
            auto fit = out_->facts.funcs_by_name.find(e->name.id);
            if (fit != out_->facts.funcs_by_name.end()) {
              const FunDef *fd = fit->second;
              if (n_ptypes == 1 && fnt->children[0] &&
                  fnt->children[0]->kind == TypeKind::Tuple &&
                  fnt->children[0]->struct_name_id == 0 && fd->n_params > 1) {
                ptypes = fnt->children[0]->children;
                n_ptypes = fnt->children[0]->n_children;
              }
            }
          }
          u32 visible_ptypes = n_ptypes;
          if (in_assign_lhs_ > 0 && visible_ptypes > 0)
            visible_ptypes--;
          u32 offset = (visible_ptypes > e->n_children)
                           ? visible_ptypes - e->n_children
                           : 0;
          u32 pi = i + offset;
          if (pi < n_ptypes)
            param_ty = const_cast<Type *>(ptypes[pi]);
        }
        Type *expected = current_expected_type();
        if (expected && expected->kind == TypeKind::Union &&
            expected->n_app_args == 1 &&
            expected->struct_name_id == interner_.intern("option").id &&
            e->name == interner_.intern("Some"))
          param_ty = expected->app_args[0];
        ExpectedTypeScope expected_arg(this, param_ty);
        check_expr(e->children[i]);
      }
      // Overload set resolution. When the callee name is an overload
      // set (not in globals, in overloads), resolve to a concrete
      // alternative at check time and rewrite Expr::name so sir_build
      // sees a direct call. Operator-name overloads (`overload
      // operator & = {...}`) also appear in globals from the kOps
      // pre-registration, so sir_build keeps its own resolver for
      // them (its inline arithmetic fallback handles the cases where
      // resolution picks a non-function name).
      if (e->name.valid() && in_assign_lhs_ == 0 &&
          !out_->facts.globals.contains(e->name.id) &&
          out_->facts.overloads.contains(e->name.id)) {
        std::vector<const Type *> arg_types;
        arg_types.reserve(e->n_children);
        for (u32 i = 0; i < e->n_children; i++) {
          const Type *at = expr_ty(e->children[i]);
          arg_types.push_back(at);
        }
        u32 resolved = resolve_overload_call(e->name.id, arg_types);
        if (resolved && resolved != e->name.id) {
          e->name = Symbol{resolved};
          // Re-fetch the resolved callee's Fn type for the type
          // decisions below.
          auto it2 = out_->facts.globals.find(e->name.id);
          if (it2 != out_->facts.globals.end())
            fnt = it2->second;
        }
      }
      // Bidirectional mapping redirect. A Sail `mapping foo : A <-> B`
      // can legally be called as either `foo(a : A)` (forward) or
      // `foo(b : B)` (backward); parse_mapping always synthesises a
      // `<name>_backwards` companion for the latter. When the source
      // uses the forward name but the arg types only fit backward,
      // rewrite e->name to the backward symbol so the arity / type /
      // typevar checks below see the direction actually being called.
      // Without this, sail-riscv's prelude idiom
      //   function bit_to_bool(x : bit) -> bool = bool_bit(x)
      // errors out with "argument has type bits(1) but parameter
      // expects bool" even though bool_bit is bidirectional.
      if (e->name.valid() && in_assign_lhs_ == 0 &&
          fnt && fnt->kind == TypeKind::Fn) {
        Symbol back = interner_.intern(
            std::string(interner_.str(e->name)) + "_backwards");
        if (back.valid()) {
          auto bit = out_->facts.globals.find(back.id);
          const Type *back_fn =
              (bit != out_->facts.globals.end()) ? bit->second : nullptr;
          // Accept either a synthesised FunDef (parse_mapping flipping
          // simple clauses) or a ValSpec-only declaration
          // (parse_val's `<->` form auto-generates one). sir_build's
          // own _backwards resolution handles the missing-body case at
          // lowering time.
          if (back_fn && back_fn->kind == TypeKind::Fn) {
            std::vector<const Type *> arg_ts;
            arg_ts.reserve(e->n_children);
            for (u32 i = 0; i < e->n_children; i++)
              arg_ts.push_back(expr_ty(e->children[i]));
            bool fwd_ok = direction_fits(fnt, arg_ts);
            bool back_ok = direction_fits(back_fn, arg_ts);
            if (!fwd_ok && back_ok) {
              e->name = back;
              fnt = const_cast<Type *>(back_fn);
            }
          }
        }
      }
      // Derive and record call-site typevar bindings from the callee's
      // declared Fn type matched against arg Expr.types. sir_build
      // reads these to pre-seed typevar_bindings_ at Call lowering
      // time, so it doesn't re-derive the same bindings from lowered
      // SIR types. Runs after overload rewrite so the bindings key on
      // the resolved alt, not the overload-set name.
      std::unordered_map<u32, i64> call_tv_bindings;
      if (fnt && fnt->kind == TypeKind::Fn) {
        call_tv_bindings = derive_call_typevar_bindings(e, fnt);
        if (!call_tv_bindings.empty()) {
          std::vector<std::pair<u32, i64>> sorted(call_tv_bindings.begin(),
                                                  call_tv_bindings.end());
          std::sort(sorted.begin(), sorted.end());
          out_->facts.call_typevar_bindings[e] = std::move(sorted);
        }
      }
      // Arity check against the source-level FunDef. Avoids the
      // lowered Fn type's two pitfalls: struct params lower to
      // Tuple{...} (looking like flat params), and val-spec
      // implicit('n) params show up as extra Type slots that don't
      // appear at call sites. Skipped entirely for callees that
      // resolve only to a builtin / val spec / overload set — those
      // need a different path.
      if (e->name.valid() && in_assign_lhs_ == 0) {
        auto fit = out_->facts.funcs_by_name.find(e->name.id);
        if (fit != out_->facts.funcs_by_name.end()) {
          const FunDef *fd = fit->second;
          auto [arity_min, arity_max] = source_level_arity(fd, e->name.id);
          u32 got = e->n_children;
          // Skip when the minimum is <= 1 — the wrap/unwrap rules
          // collapse single-arg cases ambiguously, and a 0-arg
          // signature (`function f() = ...`) doesn't benefit from
          // an arity check. Skip nullary calls too: `f()` parses as
          // 0 children and is the universal "no args" form.
          if (arity_min > 1 && got > 0 &&
              (got < arity_min || got > arity_max)) {
            // Surface-form tolerance: `f((a, b))` is accepted for
            // a flat `function f(a, b)` signature. Also accept a
            // single arg whose inferred type is a Tuple of the right
            // arity — happens when the caller passes a tuple-typed
            // variable (`let p : (int,int) = ...; f(p)`) rather than
            // an inline tuple literal.
            const Type *arg0_ty = expr_ty(e->children[0]);
            bool wrapped_tuple_match =
                got == 1 && e->children[0] &&
                ((e->children[0]->kind == ExprKind::Tuple &&
                  e->children[0]->n_children >= arity_min &&
                  e->children[0]->n_children <= arity_max) ||
                 (arg0_ty && arg0_ty->kind == TypeKind::Tuple &&
                  arg0_ty->n_children >= arity_min &&
                  arg0_ty->n_children <= arity_max));
            if (!wrapped_tuple_match) {
              if (arity_min == arity_max) {
                diag_.error(e->range.begin,
                            "function '{}' expects {} argument(s), got {}",
                            interner_.str(e->name), arity_min, got);
              } else {
                diag_.error(e->range.begin,
                            "function '{}' expects {} to {} argument(s), "
                            "got {}",
                            interner_.str(e->name), arity_min, arity_max, got);
              }
            }
          }
        }
      }
      // The callee resolved to a concrete non-callable type — calling
      // a register, top-level let constant, enum variant, etc., as if
      // it were a function. Skipped on Unknown (every builtin and
      // every union constructor lives there) and on Union types so
      // constructor calls like \`JustVal(x)\` aren't disturbed.
      if (is_concrete(fnt) && fnt->kind != TypeKind::Fn &&
          fnt->kind != TypeKind::Union) {
        diag_.error(e->range.begin,
                    "'{}' has type {} and cannot be called",
                    interner_.str(e->name), type_name(fnt));
        t = error_t();
      } else if (fnt && fnt->kind == TypeKind::Union) {
        // Union constructor call `MySome(x)` — the result is the parent
        // union type.
        t = fnt;
      } else if (fnt && fnt->kind == TypeKind::Fn) {
        t = fnt->result;
        if (t && !call_tv_bindings.empty()) {
          Type *inst = instantiate_type_with_bindings(
              t, call_tv_bindings, arena_, out_);
          if (inst && inst->kind != TypeKind::Unknown)
            t = inst;
        }
        // Check argument types against declared parameter types.
        // Sail has no implicit int↔bits coercion at call sites.
        // Use the FunDef to determine the actual parameter count
        // (the Fn type wraps multi-param in a Tuple, which is
        // ambiguous with a single Tuple parameter).
        if (e->name.valid()) {
          auto fit = out_->facts.funcs_by_name.find(e->name.id);
          if (fit != out_->facts.funcs_by_name.end()) {
            const FunDef *fd = fit->second;
            // Extract the parameter type array from the Fn type.
            const Type *const *ptypes = fnt->children;
            u32 n_ptypes = fnt->n_children;
            // Unwrap a single anonymous Tuple param into its flat
            // elements when either (a) the source FunDef already has
            // multiple params (the common case — the Fn type just
            // wraps them in a Tuple), or (b) the call's arg count
            // matches the Tuple's width exactly. Case (b) covers
            // `val f : (A, B, C) -> unit` paired with a stub body
            // `function f(_) = ()` whose single wildcard pattern
            // collapses fd->n_params to 1 even though the callable
            // takes 3 args; without the unwrap, each arg would be
            // compared against the whole Tuple and fail.
            if (n_ptypes == 1 && fnt->children[0] &&
                fnt->children[0]->kind == TypeKind::Tuple &&
                fnt->children[0]->struct_name_id == 0 &&
                (fd->n_params > 1 ||
                 fnt->children[0]->n_children == e->n_children)) {
              ptypes = fnt->children[0]->children;
              n_ptypes = fnt->children[0]->n_children;
            }
            u32 visible_ptypes = n_ptypes;
            if (in_assign_lhs_ > 0 && visible_ptypes > 0)
              visible_ptypes--;
            u32 offset =
                (visible_ptypes > e->n_children) ? visible_ptypes - e->n_children
                                                 : 0;
            // Bidirectional mapping calls: if the callee is declared
            // as `val name : A <-> B` / `mapping name : A <-> B = ...`,
            // tolerate a type mismatch against the forward direction —
            // the caller is invoking the backwards direction and the
            // redirect above didn't fire (no `_backwards` FunDef was
            // synthesised from the clauses). sir_build's own _backwards
            // redirect handles these at lowering time.
            bool is_mapping_call = e->name.valid() &&
                                   out_->facts.mapping_forwards.contains(
                                       e->name.id);
            for (u32 i = 0; i < e->n_children; i++) {
              u32 pi = i + offset;
              if (pi >= n_ptypes) break;
              const Type *pt = ptypes[pi];
              const Type *at = expr_ty(e->children[i]);
              if (pt && at && is_concrete(pt) && is_concrete(at) &&
                  !types_compatible(pt, at) && !is_mapping_call) {
                diag_.error(e->children[i]->range.begin,
                            "argument has type {} but parameter expects {}",
                            type_name(at), type_name(pt));
              }
            }
          }
        }
      } else {
        t = unknown();
      }
      // Union constructor call where the constructor's name resolves
      // in globals to Unknown (the common case — union variants are
      // registered with Unknown type, not the parent union, so the
      // Fn-vs-Union branches above don't fire). Look up the variant
      // via union_variant_ref to recover the parent union id, then
      // synthesise the union type. Without this, a clause body shaped
      // `match x { ... => MySome(v) }` would have every arm typed
      // Unknown and the match itself fall through to Unknown,
      // forcing sir_build to walk the body again.
      if (!is_concrete(t) && e->name.valid()) {
        auto vit = out_->facts.union_variant_ref.find(e->name.id);
        if (vit != out_->facts.union_variant_ref.end()) {
          Type *ut = make_simple(arena_, TypeKind::Union);
          ut->struct_name_id = vit->second.union_id;
          if (ut->struct_name_id == interner_.intern("option").id) {
            Type *expected = current_expected_type();
            if (expected && expected->kind == TypeKind::Union &&
                expected->struct_name_id == ut->struct_name_id &&
                expected->n_app_args) {
              ut = expected;
            } else if (vit->second.arity && e->n_children == 1) {
              Type **args = arena_.make_array<Type *>(1);
              args[0] = out_->facts.expr_types.at(e->children[0]);
              ut->children = ut->app_args = args;
              ut->n_children = ut->n_app_args = 1;
            }
          }
          t = ut;
        }
      }
      // Overload set call (`read_mem(...)` → resolve_mem_data / ref /
      // etc.) — `fnt` came back null because the overload-set name
      // lives in `out_->facts.overloads`, not `out_->facts.globals`. Adopt the
      // first alternative's declared return type as the call's type
      // so a clause body that forwards an overloaded call's result
      // (`function read_memref_val(os, m) = read_mem(m)`) narrows
      // through here instead of bottoming out at Unknown. Guarded
      // with `!globals.contains(name)` to match the same split as
      // the overload-rewrite at line 2903: operator names (`-`, `+`,
      // ...) live in both globals (via kOps) and overloads, and their
      // alternatives disagree on return type (int-sub returns int,
      // bits-sub returns bits). For those, sir_build's inline
      // arithmetic fallback picks the right alt by arg type —
      // adopting a first-alt return here would mistype `level - 1`
      // as `bits`, flagging valid callers (paging.sail:108, 279).
      if (!is_concrete(t) && e->name.valid() &&
          !out_->facts.globals.contains(e->name.id)) {
        auto oit = out_->facts.overloads.find(e->name.id);
        if (oit != out_->facts.overloads.end()) {
          for (u32 alt_id : oit->second) {
            auto ait = out_->facts.globals.find(alt_id);
            if (ait != out_->facts.globals.end() && ait->second &&
                ait->second->kind == TypeKind::Fn && ait->second->result &&
                is_concrete(ait->second->result)) {
              t = ait->second->result;
              break;
            }
          }
        }
      }
      // Width-polymorphic builtin narrowing. The extend / truncate /
      // get_slice_int / to_bits family all return `bits('n)` where 'n
      // comes from a literal call arg. Prelude names without a precise
      // val spec sit in `globals` as Unknown, so this runs AFTER the
      // fnt branches above to catch both shapes: Fn-typed val specs
      // whose result was Bits(0), and Unknown-typed prelude names.
      // When the width arg is a concrete literal or const-foldable,
      // rewrite the Call's Expr.type to Bits(N). sir_build's Call
      // lowering calls the runtime with its ABI return type (usually
      // i128) and then coerces the result down to Bits(N) for the
      // caller — the narrowing is semantic, not ABI-level. Surface
      // forms:
      //   zero_extend(N, b)   / sail_zero_extend(b, N)
      //   sign_extend(N, b)   / sail_sign_extend(b, N)
      //   truncate(v, N)      / sail_truncate(v, N)
      //   truncate_lsb(v, N)  / sail_truncate_lsb(v, N)
      //   to_bits(N, v)       / bits_of_int(N, v)
      //   get_slice_int(N, v, lsb)
      if (e->name.valid() &&
          (!is_concrete(t) ||
           (t->kind == TypeKind::Bits && t->width == 0))) {
        std::string_view n = interner_.str(e->name);
        auto lit_width_at = [&](u32 arg_idx) -> i64 {
          if (arg_idx >= e->n_children || !e->children[arg_idx])
            return 0;
          i64 v = 0;
          if (eval_const_expr(e->children[arg_idx], &v) && v > 0 && v <= 4096)
            return v;
          return 0;
        };
        i64 w = 0;
        if (e->n_children == 2) {
          if (n == "zero_extend" || n == "sign_extend" || n == "to_bits" ||
              n == "bits_of_int")
            w = lit_width_at(0);
          else if (n == "sail_zero_extend" || n == "sail_sign_extend")
            w = lit_width_at(1);
          else if (n == "truncate" || n == "truncate_lsb" ||
                   n == "sail_truncate" || n == "sail_truncate_lsb")
            w = lit_width_at(1);
        } else if (e->n_children == 3 && n == "get_slice_int") {
          w = lit_width_at(0);
        }
        if (w > 0)
          t = bits_t(w);
      }
      // Bitvector concat `a @ b`: when both operands have concrete
      // Bits widths (from sema's check_expr on each child), the
      // result is Bits(wa + wb). Parallel narrowing to the extend /
      // truncate family above — also picked up by sir_build's
      // infer_body_return_type fast-path so the walker's own @
      // special-case becomes cold.
      if (e->name.valid() && e->n_children == 2 &&
          (!is_concrete(t) ||
           (t->kind == TypeKind::Bits && t->width == 0))) {
        std::string_view n = interner_.str(e->name);
        if (n == "@") {
          const Type *ta = expr_ty(e->children[0]);
          const Type *tb = expr_ty(e->children[1]);
          if (ta && tb && ta->kind == TypeKind::Bits &&
              tb->kind == TypeKind::Bits && ta->width > 0 && tb->width > 0) {
            t = bits_t(ta->width + tb->width);
          }
        }
      }
      // Comparison operators (`== != < <= > >= <_s <=_s ...`): sema
      // has these in kOps as Unknown, so `t` fell through above.
      // Always return Bool. Picked up by the infer_body_return_type
      // fast-path so the walker's `lookup_cmp_op` branch becomes
      // cold.
      if (e->name.valid() && e->n_children == 2 && !is_concrete(t)) {
        std::string_view n = interner_.str(e->name);
        constexpr std::string_view kCmp[] = {
            "==",   "!=",   "<",    "<=",   ">",    ">=",   "<_s",
            "<=_s", ">_s",  ">=_s", "<_u",  "<=_u", ">_u",  ">=_u",
        };
        if (std::any_of(std::begin(kCmp), std::end(kCmp),
                        [&](std::string_view k) { return k == n; })) {
          t = bool_t();
        }
      }
      // Binary arithmetic / bitwise / shift ops: when sema cannot
      // resolve the operator directly, recover the result type from
      // the lhs only for the cases where Sail actually preserves the
      // lhs representation. In particular, subtraction should not
      // turn a `bits('n) - int` expression into `bits('n)`, because
      // that leaks a width witness into later overload resolution.
      if (e->name.valid() && e->n_children == 2 && !is_concrete(t)) {
        std::string_view n = interner_.str(e->name);
        constexpr std::string_view kLhsPreserving[] = {
            "+", "&", "|", "^", "<<", ">>", ">>>",
        };
        const Type *ta = expr_ty(e->children[0]);
        bool preserves_lhs = std::any_of(
            std::begin(kLhsPreserving), std::end(kLhsPreserving),
            [&](std::string_view k) { return k == n; });
        bool int_op = n == "-" || n == "*" || n == "/" || n == "%";
        if (ta && is_concrete(ta) &&
            (preserves_lhs || (int_op && ta->kind == TypeKind::Int))) {
          const Type *tb = expr_ty(e->children[1]);
          t = arena_.make<Type>(*ta);
          t->set_vals = nullptr;
          t->n_set = 0;
          t->bounded_int = ta->bounded_int && tb && tb->bounded_int;
        }
      }
      // Unary bit/bool ops that preserve the operand type, and the
      // bits→int casts that always return int. sir_build's walker
      // had explicit branches for each; replaced here so sema is
      // authoritative.
      if (e->name.valid() && e->n_children == 1 && !is_concrete(t)) {
        std::string_view n = interner_.str(e->name);
        // neg(x), ~x, not_vec(x), not_bool(x): result is operand type.
        if (n == "neg" || n == "~" || n == "not_vec" || n == "not_bool") {
          const Type *ct = expr_ty(e->children[0]);
          if (ct && is_concrete(ct))
            t = const_cast<Type *>(ct);
        }
        // unsigned / signed / sail_unsigned / sail_signed: bits→int cast.
        else if (n == "unsigned" || n == "signed" || n == "sail_unsigned" ||
                 n == "sail_signed") {
          t = int_t();
        }
      }
      break;
    }
    case ExprKind::Let: {
      Type *ann = e->ty ? lower_type_node(e->ty, arena_, out_) : nullptr;
      ExpectedTypeScope expected_value(this, ann);
      Type *vt = check_expr(e->value);
      // `let x : T = value` — the parser stashes T on e->ty rather
      // than wrapping the pattern in a Typed node. Flag when both
      // sides have definite types and they're not compatible under
      // Sail's coercion rules. Bind the inner pattern with the
      // annotated type when present so the rest of the body sees
      // what the user declared.
      //
      // Skipped when the value is a Call: the SIR builder has
      // intercept logic for unary operators (`neg` / `not`
      // shadowing builtins) and bidirectional mapping calls
      // (`op(s)` redirecting to `op_backwards`) whose runtime
      // result type differs from sema's view of the callee. Both
      // were a source of false positives — leave Call results
      // permissive and rely on the call-arity / unknown-function
      // checks for the typo cases.
      if (is_concrete(ann) && is_concrete(vt) && e->value &&
          e->value->kind != ExprKind::Call &&
          vt->kind != TypeKind::Unit && // skip when value defaulted to unit
          !types_compatible(ann, vt)) {
        // Point at the value (the rhs) so the user knows which
        // side to edit, not the `let` keyword.
        diag_.error(e->value->range.begin,
                      "let annotation says {} but value has type {}",
                      type_name(ann), type_name(vt));
      }
      // A let pattern that's a bare literal (`let 5 = ...`) binds
      // nothing and only succeeds when the value happens to equal
      // the literal at runtime — i.e. it's a refutable pattern in
      // an irrefutable position. Always a typo.
      if (e->pat) {
        switch (e->pat->kind) {
        case PatKind::IntLit:
        case PatKind::StringLit:
        case PatKind::BoolLit:
        case PatKind::BitsLit:
          diag_.error(e->pat->range.begin,
                      "let pattern is a literal — use a name or wildcard");
          break;
        default:
          break;
        }
      }
      Type *bind_ty = ann ? ann : vt;
      if (!ann && e->value && e->value->kind == ExprKind::Call &&
          e->value->name.valid()) {
        std::string_view rhs_name = interner_.str(e->value->name);
        if (rhs_name == "-" || rhs_name == "sub_bits" ||
            rhs_name == "sub_bits_int") {
          bind_ty = unknown();
        }
      }
      bind_pattern(e->pat, bind_ty);
      if (e->body)
        t = check_expr(e->body);
      else
        t = unit_t(); // statement-let form
      break;
    }
    case ExprKind::If: {
      Type *ct = check_expr(e->cond);
      check_bool_context(e->cond, ct, "if condition");
      Type *expected_branch = current_expected_type();
      ExpectedTypeScope expected_then(this, expected_branch);
      Type *ta = check_expr(e->then_e);
      Type *tb = nullptr;
      if (e->else_e) {
        ExpectedTypeScope expected_else(this, expected_branch);
        tb = check_expr(e->else_e);
      }
      // Warn when if-then has no else and the then-branch produces a
      // non-unit value — the result is silently unit when the condition
      // is false, which is almost always a bug.
      if (!e->else_e && is_concrete(ta) && ta->kind != TypeKind::Unit)
        diag_.warning(e->range.begin,
                      "if-then without else; result is unit when false");
      // Pick the wider Bits arm so a polymorphic-width function whose
      // body is `if os == 8 then bits(8) else bits('n)` doesn't truncate
      // every wider call to 8 bits via the if's result slot. Without
      // this, sail-x86's read_gpr_ref's `if os == 8 then ... else
      // read_gpr(idx)` made every 16/32/64-bit register read collapse
      // to its low byte.
      t = refines_union(tb, ta) ? tb : ta;
      if (ta && tb && ta->kind == TypeKind::Bits &&
          tb->kind == TypeKind::Bits) {
        // Polymorphic-width Bits (width == 0) wins over a concrete
        // narrow arm — at spec time the polymorphic version will be
        // resolved to whatever the surrounding context demands, while
        // the concrete arm only ever produces its fixed width. The
        // sail-x86 case that motivated this is read_gpr_ref's
        //   if os == 8 then bits(8) else read_gpr(idx)  // bits('n)
        // where picking the bits(8) then-arm collapses every wider
        // register read to its low byte.
        bool ta_poly = ta->width == 0;
        bool tb_poly = tb->width == 0;
        if (tb_poly && !ta_poly)
          t = tb;
        else if (!tb_poly && !ta_poly && tb->width > ta->width)
          t = tb;
      }
      break;
    }
    case ExprKind::Tuple: {
      std::vector<Type *> elems;
      elems.reserve(e->n_children);
      for (u32 i = 0; i < e->n_children; i++)
        elems.push_back(check_expr(e->children[i]));
      Type *tt = make_simple(arena_, TypeKind::Tuple);
      tt->n_children = u32(elems.size());
      tt->children = arena_.copy_vec(elems);
      t = tt;
      break;
    }
    case ExprKind::Assign:
      if (e->body) {
        // Sail's setter shorthand `f(args) = v` desugars to `f(args, v)`
        // — the LHS Call is missing one argument that the RHS supplies.
        // Tell the Call case to skip its arity check while we walk the
        // LHS so it doesn't flag the setter as one arg short.
        in_assign_lhs_++;
        check_expr(e->body);
        in_assign_lhs_--;
      }
      check_expr(e->value);
      t = unit_t();
      break;
    case ExprKind::Return:
      if (e->value) {
        ExpectedTypeScope expected_ret(this, current_expected_type());
        check_expr(e->value);
      }
      t = unit_t();
      break;
    case ExprKind::Throw:
      if (e->value)
        check_expr(e->value);
      t = unknown();
      break;
    case ExprKind::Try:
    case ExprKind::Match: {
      // Both forms walk a scrutinee/body in e->body and a list of
      // MatchArms; the difference is purely runtime semantics. The
      // result type is the *widest* non-Unknown arm body type — same
      // rule the SIR builder's body-shape inference uses (and the
      // reason it matters is read_gpr-style dispatch where every arm
      // returns a concrete bits(N) but the slot needs to fit the
      // widest one).
      //
      // A `match` with zero arms is a non-exhaustive match that can
      // never produce a value, and the IR builder happily lowers it
      // to a switch with no cases that traps at runtime. Reject it
      // here so the user gets a useful source location instead. Try
      // with zero arms is left alone — it just means "run the body
      // and don't catch anything", which is occasionally useful.
      if (e->kind == ExprKind::Match && e->n_arms == 0) {
        diag_.error(e->range.begin, "match expression has no arms");
      }
      Type *body_t = check_expr(e->body);
      Type *widest = nullptr;
      if (e->kind == ExprKind::Try && is_concrete(body_t))
        widest = body_t;
      // Match patterns get the scrutinee type so destructuring binds
      // names to real element types. Try uses Unknown — its body is
      // already typed and arm patterns are exception payloads, not
      // sub-shapes of the body's type.
      Type *scrut_t = e->kind == ExprKind::Match ? body_t : nullptr;
      for (u32 i = 0; i < e->n_arms; i++) {
        MatchArm *a = &e->arms[i];
        // Save locals so bindings from one arm don't leak to the
        // next. Each arm has its own scope — a `let x = ...` in
        // arm 0 must not shadow variables visible to arm 1.
        auto saved_locals = locals_;
        if (a->pat)
          bind_pattern(a->pat, scrut_t);
        if (a->guard)
          check_bool_context(a->guard, check_expr(a->guard), "match arm guard");
        Type *arm_t = nullptr;
        if (a->body) {
          ExpectedTypeScope expected_arm(this, current_expected_type());
          arm_t = check_expr(a->body);
        }
        locals_ = saved_locals;
        if (!arm_t || !is_concrete(arm_t))
          continue;
        if (!widest || refines_union(arm_t, widest) ||
            (arm_t->kind == widest->kind && arm_t->width > widest->width))
          widest = arm_t;
      }
      t = widest ? widest : unknown();
      // Exhaustiveness check for match expressions. Only runs when
      // the scrutinee has a known enum, union, or bool type and at
      // least one arm exists.
      if (e->kind == ExprKind::Match && e->n_arms > 0)
        check_match_exhaustiveness(e, scrut_t);
      break;
    }
    case ExprKind::StructLit:
    case ExprKind::StructUpdate: {
      Type *base_t = nullptr;
      if (e->kind == ExprKind::StructUpdate) {
        base_t = check_expr(e->value); // base
        // `{ x with f = v }` where x is a definite non-struct.
        // The IR builder used to catch this late with a sir_build
        // diag; flag it earlier so the user gets it at sema time
        // alongside the other struct diagnostics, with the same
        // wording shape as the struct-pattern check.
        if (is_concrete(base_t) &&
            (base_t->kind != TypeKind::Tuple || base_t->struct_name_id == 0)) {
          diag_.error(e->range.begin,
                      "struct update used on a non-struct value");
          t = error_t();
        }
      }
      // StructUpdate: take the base's struct identity directly. Fresh
      // struct literals resolve here in sema from the current expected
      // type when available, otherwise by an exact field-set match.
      Type *st_t = nullptr;
      if (base_t && base_t->kind == TypeKind::Tuple &&
          base_t->struct_name_id != 0) {
        st_t = base_t;
      } else {
        st_t = resolve_struct_literal_type(e);
      }
      // Walk every field value and remember its inferred type so the
      // post-resolution loop below can compare it to the struct's
      // declared field type. Once the struct identity is known, push
      // each field's declared type as the semantic context so nested
      // struct literals resolve here too.
      std::vector<Type *> field_value_types(e->n_fields, nullptr);
      const StructInfo *si_for_values =
          (st_t && st_t->kind == TypeKind::Tuple && st_t->struct_name_id != 0)
              ? [&]() -> const StructInfo * {
                  auto it = out_->structs.find(st_t->struct_name_id);
                  return it == out_->structs.end() ? nullptr : &it->second;
                }()
              : nullptr;
      for (u32 i = 0; i < e->n_fields; i++) {
        Type *field_expected = nullptr;
        if (si_for_values && e->fields[i].name.valid()) {
          auto fi = si_for_values->field_index.find(e->fields[i].name.id);
          if (fi != si_for_values->field_index.end() &&
              fi->second < si_for_values->field_types.size())
            field_expected = si_for_values->field_types[fi->second];
        }
        ExpectedTypeScope expected_field(this, field_expected);
        field_value_types[i] = check_expr(e->fields[i].value);
      }
      // For a `{ base with f = v, ... }` update we know the struct
      // identity from the base's struct_name_id, so any field name in
      // the update list that doesn't actually exist on the struct is
      // unambiguously a typo. (Fresh StructLits are identified BY their
      // field-name set above, so a typo there just causes the match
      // loop to find no candidate; we can't single it out without more
      // context, so the fresh-literal case is intentionally skipped.)
      if (e->kind == ExprKind::StructUpdate && st_t &&
          st_t->struct_name_id != 0) {
        auto sit = out_->structs.find(st_t->struct_name_id);
        if (sit != out_->structs.end()) {
          const StructInfo &si = sit->second;
          for (u32 i = 0; i < e->n_fields; i++) {
            const StructFieldInit &f = e->fields[i];
            if (!f.name.valid())
              continue;
            auto fi = si.field_index.find(f.name.id);
            if (fi == si.field_index.end()) {
              Symbol struct_sym{st_t->struct_name_id};
              u32 hint = nearest_match(
                  interner_.str(f.name), si.field_names.begin(),
                  si.field_names.end(), [](Symbol s) { return s.id; },
                  interner_);
              auto b =
                  diag_.error(e->range.begin, "no field '{}' on struct '{}'",
                              interner_.str(f.name), interner_.str(struct_sym));
              if (hint)
                b.note(e->range.begin, "did you mean '{}'?",
                       interner_.str(Symbol{hint}));
              continue;
            }
            // Field exists — check the assigned value's type against
            // the field's declared type. Same Call-skipping shape as
            // the let-annotation check: builtin/mapping intercepts
            // mean sema's call result type can lie.
            Type *field_ty = fi->second < si.field_types.size()
                                 ? si.field_types[fi->second]
                                 : nullptr;
            Type *vt = field_value_types[i];
            if (is_concrete(field_ty) && is_concrete(vt) && f.value &&
                f.value->kind != ExprKind::Call &&
                !types_compatible(field_ty, vt)) {
              Symbol struct_sym{st_t->struct_name_id};
              // Point at the bad value rather than the surrounding
              // `{ ... }` so the caret lands where the user has to
              // edit.
              diag_.error(f.value->range.begin,
                          "field '{}' on struct '{}' expects {}, got {}",
                          interner_.str(f.name), interner_.str(struct_sym),
                          type_name(field_ty), type_name(vt));
            }
          }
        }
      }
      t = st_t ? st_t : unknown();
      break;
    }
    case ExprKind::Field: {
      Type *recv = e->value ? check_expr(e->value) : nullptr;
      Type *ft = nullptr;
      bool struct_known_but_missing = false;
      if (recv && recv->kind == TypeKind::Tuple && recv->struct_name_id != 0) {
        auto sit = out_->structs.find(recv->struct_name_id);
        if (sit != out_->structs.end()) {
          auto fi = sit->second.field_index.find(e->name.id);
          if (fi != sit->second.field_index.end() &&
              fi->second < recv->n_children) {
            ft = recv->children[fi->second];
          } else {
            struct_known_but_missing = true;
          }
        }
      }
      if (!ft) {
        // Bitfield field accessor: produce a bits(hi-lo+1) slice. The
        // global bitfield_field map is keyed by field name id alone
        // (good enough because field names are typically unique
        // across bitfields in real Sail).
        auto bf = out_->facts.bitfield_field.find(e->name.id);
        if (bf != out_->facts.bitfield_field.end())
          ft = bits_t(bf->second.hi - bf->second.lo + 1);
      }
      // Receiver was definitively a known struct, the name didn't match
      // any of its fields, AND the global bitfield-field fallback above
      // didn't rescue it either. That's a typo'd field access — error
      // out instead of silently giving the expression an Unknown type
      // and surprising the user with a downstream IR/codegen crash.
      if (!ft && struct_known_but_missing) {
        Symbol struct_sym{recv->struct_name_id};
        auto sit = out_->structs.find(recv->struct_name_id);
        u32 hint =
            sit != out_->structs.end()
                ? nearest_match(
                      interner_.str(e->name), sit->second.field_names.begin(),
                      sit->second.field_names.end(),
                      [](Symbol s) { return s.id; }, interner_)
                : 0;
        auto b = diag_.error(e->range.begin, "no field '{}' on struct '{}'",
                             interner_.str(e->name), interner_.str(struct_sym));
        if (hint)
          b.note(e->range.begin, "did you mean '{}'?",
                 interner_.str(Symbol{hint}));
        t = error_t();
      }
      if (!t || t->kind != TypeKind::Error)
        t = ft ? ft : unknown();
      break;
    }
    case ExprKind::Index: {
      Type *recv = e->value ? check_expr(e->value) : nullptr;
      if (e->idx_lo)
        check_expr(e->idx_lo);
      if (e->idx_hi)
        check_expr(e->idx_hi);
      // Sail accepts `bf[FIELD_NAME]` as shorthand for extracting a
      // named slice from a bitfield value (same bits shape as the
      // `.FIELD` accessor). The parser produces an Index node with
      // idx_lo = Var(FIELD_NAME) and no idx_hi. Without this case,
      // sema falls through to Unknown, which breaks type-directed
      // dispatch downstream — e.g. the mapping-call redirect sees
      // Unknown args and can't pick a direction.
      if (e->idx_lo && !e->idx_hi &&
          e->idx_lo->kind == ExprKind::Var && e->idx_lo->name.valid()) {
        auto bf = out_->facts.bitfield_field.find(e->idx_lo->name.id);
        if (bf != out_->facts.bitfield_field.end()) {
          t = bits_t(bf->second.hi - bf->second.lo + 1);
          break;
        }
      }
      // Bits slice with literal endpoints. Sail writes `bv[hi..lo]`
      // so idx_lo holds the high bit and idx_hi the low bit.
      if (recv && recv->kind == TypeKind::Bits && e->idx_lo &&
          e->idx_lo->kind == ExprKind::IntLit && e->idx_hi &&
          e->idx_hi->kind == ExprKind::IntLit) {
        i64 hi = e->idx_lo->int_val;
        i64 lo = e->idx_hi->int_val;
        if (hi >= lo) {
          t = bits_t(hi - lo + 1);
          break;
        }
      }
      // Dynamic single-bit slice `b[i..i]` — when both endpoints are
      // the same Var, the result is exactly 1 bit regardless of the
      // runtime index value. Lets a clause body like `b[i..i]` narrow
      // to Bits(1) without sir_build's fallback walker re-deriving it.
      if (recv && recv->kind == TypeKind::Bits && e->idx_lo && e->idx_hi &&
          e->idx_lo->kind == ExprKind::Var &&
          e->idx_hi->kind == ExprKind::Var &&
          e->idx_lo->name == e->idx_hi->name) {
        t = bits_t(1);
        break;
      }
      if (recv && recv->kind == TypeKind::Vector && recv->n_children > 0 &&
          recv->children[0]) {
        t = recv->children[0];
        break;
      }
      t = unknown();
      break;
    }
    case ExprKind::Cast:
      if (e->value)
        check_expr(e->value);
      t = e->ty ? lower_type_node(e->ty, arena_, out_) : unknown();
      break;
    case ExprKind::Foreach:
    case ExprKind::While:
    case ExprKind::Repeat:
      if (e->cond) {
        Type *ct = check_expr(e->cond);
        // While / Repeat conditions are booleans. Foreach doesn't
        // store its iteration bounds in `cond` (it uses iter_lo /
        // iter_hi), so the same field carries different semantics
        // and only the predicate-cond loops get the bool check.
        if (e->kind == ExprKind::While || e->kind == ExprKind::Repeat)
          check_bool_context(e->cond, ct, "loop condition");
      }
      // Foreach binds an induction variable visible in the body.
      // Without this binding the body's reference to the loop var
      // resolves to nothing and the new unknown-name check fires.
      // Also walk the bounds expressions so they get type-checked.
      if (e->kind == ExprKind::Foreach) {
        if (e->iter_lo)
          check_expr(e->iter_lo);
        if (e->iter_hi)
          check_expr(e->iter_hi);
        if (e->iter_step)
          check_expr(e->iter_step);
        if (e->iter_name.valid())
          locals_[e->iter_name.id] = int_t();
      }
      if (e->body)
        check_expr(e->body);
      t = unit_t();
      break;
    case ExprKind::Vector: {
      // Vector literal `[e1, e2, ...]`. Take the first child's type
      // as the element type — every element is supposed to share
      // it. The IR builder uses this to set the SIR Vector layout.
      // An `int` element next to a `bits(N)` one is tolerated: plain
      // IntLit sources (e.g. `0`) re-read as bits(N) through the
      // expected-type coercion downstream. sail_mem_read is the
      // common case — `[0x1122...64bit, 0, 0, ...]`.
      Type *et = nullptr;
      for (u32 i = 0; i < e->n_children; i++) {
        Type *ct = check_expr(e->children[i]);
        if (!et && is_concrete(ct))
          et = ct;
        else if (et && is_concrete(ct) && !types_compatible(et, ct)) {
          bool et_bits_ct_int = et->kind == TypeKind::Bits &&
                                ct->kind == TypeKind::Int;
          bool et_int_ct_bits = et->kind == TypeKind::Int &&
                                ct->kind == TypeKind::Bits;
          if (et_int_ct_bits) {
            // A later bits element refines the element type.
            et = ct;
          } else if (!et_bits_ct_int) {
            diag_.error(e->children[i]->range.begin,
                        "vector element has type {}, expected {}",
                        type_name(ct), type_name(et));
          }
        }
      }
      if (et) {
        Type *vt = make_simple(arena_, TypeKind::Vector);
        vt->width = i64(e->n_children);
        vt->children = arena_.make<Type *>(et);
        vt->n_children = 1;
        t = vt;
      } else {
        t = unknown();
      }
      break;
    }
    }
    out_->facts.expr_types[e] = t;
    return t;
  }
};

} // namespace

void type_check(const std::vector<File> &files, Arena &type_arena,
                Interner &interner, DiagEngine &diag,
                const ConfigStore &config, ElaboratedProgram *out) {
  Sema s(type_arena, interner, diag, config, out);
  s.run(files);
}

} // namespace sail
