#ifndef SAIL_AST_AST_DUMP_H
#define SAIL_AST_AST_DUMP_H

#include <string>
#include <vector>

#include "ast/ast.h"
#include "support/intern.h"

namespace sail {

// Render parsed Files as a human-readable text dump. Used by the
// driver's --dump-ast flag for debugging the parser. Covers
// declarations, expression trees, patterns, and type nodes. Format
// is for human consumption only — not stable.
std::string ast_dump(const std::vector<File> &files, const Interner &interner);

} // namespace sail

#endif
