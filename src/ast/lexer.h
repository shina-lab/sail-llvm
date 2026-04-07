#ifndef SAIL_AST_LEXER_H
#define SAIL_AST_LEXER_H

#include <vector>

#include "ast/tokens.h"
#include "driver/diag.h"
#include "support/intern.h"
#include "support/source_manager.h"

namespace sail {

// Lex a single Sail source file into a token vector. The terminator is an
// Eof token. Comments and whitespace are skipped. Errors are reported to
// `diag`.
std::vector<Token> lex_file(const SourceManager &sm, uint32_t file_id,
                            Interner &interner, DiagEngine &diag);

}  // namespace sail

#endif
