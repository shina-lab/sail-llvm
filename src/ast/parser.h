#ifndef SAIL_AST_PARSER_H
#define SAIL_AST_PARSER_H

#include <vector>

#include "ast/ast.h"
#include "ast/tokens.h"
#include "driver/diag.h"
#include "support/arena.h"
#include "support/intern.h"

namespace sail {

// Parse a token stream into a File AST. Allocates AST nodes in `arena`.
// Errors are reported through `diag`. On error returns a partial AST.
File parse_file(const std::vector<Token> &tokens, uint32_t file_id,
                Arena &arena, Interner &interner, DiagEngine &diag);

}  // namespace sail

#endif
