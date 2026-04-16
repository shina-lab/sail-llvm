#ifndef SAIL_AST_CANONICALIZE_H
#define SAIL_AST_CANONICALIZE_H

#include <vector>

#include "ast/ast.h"
#include "support/arena.h"
#include "support/intern.h"

namespace sail {

// Post-parse canonicalization: merge `function clause f(...) = ...`
// groups into a single synthetic FunDef whose body is a match over
// a tuple of synthesized parameters. The caller passes the flat list
// of FunDefs produced by the parser (already collected from all
// files); the returned list replaces it with canonicalized entries.
//
// Synthetic `FunDef` / `Expr` / `Pattern` / `MatchArm` / `Param` nodes
// are allocated in `arena`. Clause bodies are borrowed (the original
// FunDefs' bodies are spliced in as match-arm bodies). This function
// makes no type-level decisions — it is a pure AST transformation
// that runs before semantic analysis.
std::vector<FunDef *> merge_clauses(const std::vector<FunDef *> &funcs,
                                    Arena &arena, Interner &interner);

} // namespace sail

#endif
