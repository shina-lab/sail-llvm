#ifndef SAIL_CODEGEN_LLVM_WRITER_H
#define SAIL_CODEGEN_LLVM_WRITER_H

#include <cstdint>
#include <string>
#include <string_view>

#include "ir/sir.h"

namespace sail {

// Maps an SIR type to its LLVM IR text form.
std::string llvm_type(SType t);

// Append an escaped LLVM IR string literal to `out` for the given raw bytes.
void llvm_emit_string_literal(std::string &out, std::string_view bytes);

}  // namespace sail

#endif
