// Phase 1 type checker: monomorphic, ad-hoc.
//
// Just enough to elaborate `hello.sail`. Walks the AST, checks that
// referenced names exist, and assigns Type* to each Expr. Phase 2 replaces
// this with a real bidirectional checker against hash-consed types.

#include "sema/type_check.h"

#include <cstring>
#include <string>

namespace sail {

const char *type_name(TypeKind k) {
  switch (k) {
    case TypeKind::Unit: return "unit";
    case TypeKind::Bool: return "bool";
    case TypeKind::Int: return "int";
    case TypeKind::String: return "string";
    case TypeKind::Bits: return "bits";
    case TypeKind::Tuple: return "tuple";
    case TypeKind::Fn: return "fn";
    case TypeKind::Unknown: return "?";
  }
  return "?";
}

namespace {

Type *make_simple(Arena &a, TypeKind k) {
  Type *t = a.make<Type>();
  t->kind = k;
  return t;
}

Type *lower_type_node(const TypeNode *tn, Arena &a) {
  if (!tn) return make_simple(a, TypeKind::Unit);
  switch (tn->kind) {
    case TypeNodeKind::Unit: return make_simple(a, TypeKind::Unit);
    case TypeNodeKind::Bool: return make_simple(a, TypeKind::Bool);
    case TypeNodeKind::Int: return make_simple(a, TypeKind::Int);
    case TypeNodeKind::String: return make_simple(a, TypeKind::String);
    case TypeNodeKind::Bits: {
      Type *t = make_simple(a, TypeKind::Bits);
      t->width = tn->bits_width;
      return t;
    }
    case TypeNodeKind::Tuple: {
      Type *t = make_simple(a, TypeKind::Tuple);
      t->n_children = tn->n_children;
      Type **kids = a.make_array<Type *>(tn->n_children);
      for (uint32_t i = 0; i < tn->n_children; i++)
        kids[i] = lower_type_node(tn->children[i], a);
      t->children = kids;
      return t;
    }
    case TypeNodeKind::Fn: {
      Type *t = make_simple(a, TypeKind::Fn);
      t->n_children = tn->n_children;
      Type **kids = a.make_array<Type *>(tn->n_children);
      for (uint32_t i = 0; i < tn->n_children; i++)
        kids[i] = lower_type_node(tn->children[i], a);
      t->children = kids;
      t->result = lower_type_node(tn->result, a);
      return t;
    }
    case TypeNodeKind::Named:
      // Phase 1: unknown named types treated as unit (will be flagged elsewhere).
      return make_simple(a, TypeKind::Unit);
  }
  return make_simple(a, TypeKind::Unit);
}

Type *make_fn(Arena &a, std::vector<Type *> params, Type *ret) {
  Type *t = make_simple(a, TypeKind::Fn);
  t->n_children = uint32_t(params.size());
  Type **kids = a.make_array<Type *>(params.size());
  for (size_t i = 0; i < params.size(); i++) kids[i] = params[i];
  t->children = kids;
  t->result = ret;
  return t;
}

}  // namespace

Type *make_builtin_print_endline(Arena &arena) {
  return make_fn(arena, {make_simple(arena, TypeKind::String)},
                 make_simple(arena, TypeKind::Unit));
}

namespace {

class Sema {
public:
  Sema(Arena &a, Interner &i, DiagEngine &d, ElaboratedProgram *out)
      : arena_(a), interner_(i), diag_(d), out_(out) {}

  void run(const std::vector<File> &files) {
    install_builtins();
    // First pass: register all top-level function signatures.
    for (const File &f : files) {
      for (uint32_t i = 0; i < f.n_decls; i++) {
        const Decl *d = f.decls[i];
        if (d->kind == DeclKind::FunDef) {
          register_fundef(d->fun);
        } else if (d->kind == DeclKind::ValSpec) {
          out_->globals[d->name.id] = lower_type_node(d->type, arena_);
        }
      }
    }
    // Second pass: check bodies.
    for (const File &f : files) {
      for (uint32_t i = 0; i < f.n_decls; i++) {
        const Decl *d = f.decls[i];
        if (d->kind == DeclKind::FunDef) check_fundef(d->fun);
      }
    }
  }

private:
  Arena &arena_;
  Interner &interner_;
  DiagEngine &diag_;
  ElaboratedProgram *out_;

  // Local scope for body checking. Phase 1 single-stack.
  std::unordered_map<uint32_t, Type *> locals_;

  void install_builtins() {
    // print_endline : string -> unit
    Symbol p = interner_.intern("print_endline");
    out_->globals[p.id] = make_builtin_print_endline(arena_);
    Symbol p2 = interner_.intern("prerr_endline");
    out_->globals[p2.id] = make_builtin_print_endline(arena_);
  }

  void register_fundef(FunDef *fd) {
    std::vector<Type *> params;
    for (uint32_t i = 0; i < fd->n_params; i++) {
      params.push_back(lower_type_node(fd->params[i]->ty, arena_));
    }
    Type *ret =
        fd->return_ty ? lower_type_node(fd->return_ty, arena_)
                      : make_simple(arena_, TypeKind::Unit);
    Type *fn = make_fn(arena_, params, ret);
    out_->globals[fd->name.id] = fn;
    out_->functions.push_back(fd);
  }

  void check_fundef(FunDef *fd) {
    locals_.clear();
    Type *fn = out_->globals[fd->name.id];
    for (uint32_t i = 0; i < fd->n_params; i++) {
      locals_[fd->params[i]->name.id] = fn->children[i];
    }
    Type *body_ty = check_expr(fd->body);
    Type *expected = fn->result;
    if (!type_eq(body_ty, expected)) {
      // Allow body returning unit or matching expected.
      if (!(expected->kind == TypeKind::Unit && body_ty->kind == TypeKind::Unit)) {
        diag_.error(fd->body->range.begin,
                    std::string("function body type mismatch: expected ") +
                        type_name(expected->kind) + ", got " +
                        type_name(body_ty->kind));
      }
    }
  }

  Type *check_expr(Expr *e) {
    if (!e) return make_simple(arena_, TypeKind::Unit);
    Type *t = nullptr;
    switch (e->kind) {
      case ExprKind::IntLit: t = make_simple(arena_, TypeKind::Int); break;
      case ExprKind::StringLit: t = make_simple(arena_, TypeKind::String); break;
      case ExprKind::BoolLit: t = make_simple(arena_, TypeKind::Bool); break;
      case ExprKind::UnitLit: t = make_simple(arena_, TypeKind::Unit); break;
      case ExprKind::BitsLit: t = make_simple(arena_, TypeKind::Bits); break;
      case ExprKind::Var: {
        auto it = locals_.find(e->name.id);
        if (it != locals_.end()) {
          t = it->second;
        } else {
          auto git = out_->globals.find(e->name.id);
          if (git != out_->globals.end()) {
            t = git->second;
          } else {
            diag_.error(e->range.begin,
                        std::string("undefined identifier: ") +
                            std::string(interner_.str(e->name)));
            t = make_simple(arena_, TypeKind::Unit);
          }
        }
        break;
      }
      case ExprKind::Block: {
        Type *last = make_simple(arena_, TypeKind::Unit);
        for (uint32_t i = 0; i < e->n_children; i++)
          last = check_expr(e->children[i]);
        t = last;
        break;
      }
      case ExprKind::Call: {
        // Look up callee type.
        Type *fnt = nullptr;
        auto git = out_->globals.find(e->name.id);
        if (git != out_->globals.end()) fnt = git->second;
        else {
          diag_.error(e->range.begin,
                      std::string("undefined function: ") +
                          std::string(interner_.str(e->name)));
        }
        for (uint32_t i = 0; i < e->n_children; i++) check_expr(e->children[i]);
        if (fnt && fnt->kind == TypeKind::Fn) {
          t = fnt->result;
        } else {
          t = make_simple(arena_, TypeKind::Unit);
        }
        break;
      }
      case ExprKind::Let: {
        Type *vt = check_expr(e->value);
        if (e->pat && e->pat->kind == PatKind::Var) {
          locals_[e->pat->name.id] = vt;
        }
        t = check_expr(e->body);
        break;
      }
      case ExprKind::If: {
        check_expr(e->cond);
        Type *ta = check_expr(e->then_e);
        if (e->else_e) check_expr(e->else_e);
        t = ta;
        break;
      }
      case ExprKind::Tuple: {
        std::vector<Type *> elems;
        for (uint32_t i = 0; i < e->n_children; i++)
          elems.push_back(check_expr(e->children[i]));
        Type *tt = make_simple(arena_, TypeKind::Tuple);
        tt->n_children = uint32_t(elems.size());
        Type **kids = arena_.make_array<Type *>(elems.size());
        for (size_t i = 0; i < elems.size(); i++) kids[i] = elems[i];
        tt->children = kids;
        t = tt;
        break;
      }
      case ExprKind::Assign:
        check_expr(e->value);
        t = make_simple(arena_, TypeKind::Unit);
        break;
      case ExprKind::Return:
        if (e->value) check_expr(e->value);
        t = make_simple(arena_, TypeKind::Unit);
        break;
      case ExprKind::Throw:
      case ExprKind::Match:
      default:
        // Phase 1 unsupported expression kind; treat as unit so we can
        // still build hello.sail. Phase 2 elaborator handles the rest.
        t = make_simple(arena_, TypeKind::Unit);
        break;
    }
    e->type = t;
    return t;
  }
};

}  // namespace

void type_check(const std::vector<File> &files, Arena &type_arena,
                Interner &interner, DiagEngine &diag,
                ElaboratedProgram *out) {
  Sema s(type_arena, interner, diag, out);
  s.run(files);
}

}  // namespace sail
