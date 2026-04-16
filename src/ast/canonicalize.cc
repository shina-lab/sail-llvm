#include "ast/canonicalize.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace sail {

namespace {

Expr *make_expr(Arena &a, ExprKind k) {
  Expr *e = a.make<Expr>();
  e->kind = k;
  return e;
}

Pattern *make_pattern(Arena &a, PatKind k) {
  Pattern *p = a.make<Pattern>();
  p->kind = k;
  return p;
}

} // namespace

// Group FunDefs by name; when any group contains a `function clause
// ...` entry, replace the group with a single synthetic FunDef whose
// body is a match over a tuple of synthetic params and whose arms
// carry the original clause bodies. Non-clause duplicates inside a
// group are also absorbed: their bodies become trailing arms with
// var-pattern or wildcard dispatch built from the original param
// names, so the merged function still covers the "unlabelled
// repeated definition" surface form (`function f(0) = ...; function
// f(n) = ...` without the `clause` keyword).
std::vector<FunDef *> merge_clauses(const std::vector<FunDef *> &funcs,
                                    Arena &arena, Interner &interner) {
  if (funcs.empty())
    return funcs;

  // Group (order-insensitive; clauses need not be contiguous — a val
  // spec or unrelated decl may sit between them). Preserve within-
  // group source order so match dispatch follows author intent.
  std::unordered_map<u32, std::vector<size_t>> groups;
  std::vector<u32> order;
  bool any_clauses = false;
  for (size_t i = 0; i < funcs.size(); i++) {
    FunDef *fd = funcs[i];
    if (fd->is_clause)
      any_clauses = true;
    auto &idxs = groups[fd->name.id];
    if (idxs.empty())
      order.push_back(fd->name.id);
    idxs.push_back(i);
  }
  if (!any_clauses)
    return funcs;

  std::vector<FunDef *> merged;
  merged.reserve(funcs.size());
  for (u32 nid : order) {
    const std::vector<size_t> &idxs = groups[nid];
    auto fit = std::find_if(idxs.begin(), idxs.end(),
                            [&](size_t i) { return funcs[i]->is_clause; });
    if (fit == idxs.end()) {
      merged.push_back(funcs[idxs[0]]);
      continue;
    }
    FunDef *first = funcs[*fit];
    u32 arity = first->n_params;

    // Synthetic params named __clause_arg_N. Pull a type annotation
    // from the first clause in the group that provides one.
    Param **ps = arity ? arena.make_array<Param *>(arity) : nullptr;
    for (u32 k = 0; k < arity; k++) {
      Param *p = arena.make<Param>();
      std::string nm = "__clause_arg_" + std::to_string(k);
      Symbol s = interner.intern(nm);
      p->name = s;
      for (size_t i : idxs) {
        FunDef *c = funcs[i];
        if (k < c->n_params && c->params[k]->ty) {
          p->ty = c->params[k]->ty;
          break;
        }
      }
      ps[k] = p;
    }

    // Scrutinee: single Var when arity == 1, else a Tuple of Vars.
    auto make_var = [&](Symbol name) {
      Expr *v = make_expr(arena, ExprKind::Var);
      v->name = name;
      return v;
    };
    Expr *scrut = nullptr;
    if (arity == 1) {
      scrut = make_var(ps[0]->name);
    } else {
      Expr *tup = make_expr(arena, ExprKind::Tuple);
      Expr **kids = arena.make_array<Expr *>(arity);
      for (u32 k = 0; k < arity; k++)
        kids[k] = make_var(ps[k]->name);
      tup->children = kids;
      tup->n_children = arity;
      scrut = tup;
    }

    // Build match arms. For clauses use param_pat. For unlabelled
    // same-name FunDefs synthesize a pattern from the original param
    // names (Var when single, Tuple-of-Vars/Wildcards when multi).
    auto wildcard = [&] { return make_pattern(arena, PatKind::Wildcard); };
    auto var_pat = [&](Symbol name) {
      Pattern *p = make_pattern(arena, PatKind::Var);
      p->name = name;
      return p;
    };
    std::vector<MatchArm> arm_vec;
    for (size_t i : idxs) {
      FunDef *c = funcs[i];
      MatchArm a;
      if (c->is_clause && c->param_pat) {
        a.pat = c->param_pat;
      } else if (c->n_params == 1 && c->params &&
                 c->params[0]->name.valid()) {
        a.pat = var_pat(c->params[0]->name);
      } else if (c->n_params > 1) {
        Pattern *tp = make_pattern(arena, PatKind::Tuple);
        tp->n_children = c->n_params;
        Pattern **kids = arena.make_array<Pattern *>(c->n_params);
        for (u32 k = 0; k < c->n_params; k++) {
          kids[k] = c->params[k]->name.valid()
                        ? var_pat(c->params[k]->name)
                        : wildcard();
        }
        tp->children = kids;
        a.pat = tp;
      } else {
        a.pat = wildcard();
      }
      a.body = c->body;
      if (c->is_clause && c->clause_guard)
        a.guard = c->clause_guard;
      arm_vec.push_back(a);
    }
    MatchArm *arms = arena.copy_vec(arm_vec);

    Expr *m = make_expr(arena, ExprKind::Match);
    m->body = scrut;
    m->arms = arms;
    m->n_arms = u32(arm_vec.size());

    // Return type: first clause with an explicit return_ty wins.
    TypeNode *ret_ty = nullptr;
    for (size_t i : idxs) {
      FunDef *c = funcs[i];
      if (c->return_ty) {
        ret_ty = c->return_ty;
        break;
      }
    }

    FunDef *mf = arena.make<FunDef>();
    mf->name = first->name;
    mf->n_params = arity;
    mf->params = ps;
    mf->return_ty = ret_ty;
    mf->body = m;
    mf->is_clause = false;
    merged.push_back(mf);
  }
  return merged;
}

} // namespace sail
