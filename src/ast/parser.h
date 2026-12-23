#ifndef SAIL_AST_PARSER_H
#define SAIL_AST_PARSER_H

#include <string_view>
#include <vector>

#include "ast/ast.h"
#include "ast/tokens.h"
#include "driver/diag.h"
#include "support/arena.h"
#include "support/intern.h"

namespace sail {

// Resolve conditionals in source order before parsing files in parallel.
// Definitions are shared by the files in one compilation.
void preprocess(std::vector<std::vector<Token>> &files, const SourceManager &sm,
                Interner &interner, std::string_view target, DiagEngine &diag);

// Parse a token stream into a File AST. Allocates AST nodes in `arena`.
// Errors are reported through `diag`. On error returns a partial AST.
File parse_file(const std::vector<Token> &tokens, u32 file_id, Arena &arena,
                Interner &interner, DiagEngine &diag);

} // namespace sail

#endif
