#ifndef SAIL_CODEGEN_LOWER_H
#define SAIL_CODEGEN_LOWER_H

#include <string>

#include "ir/sir.h"
#include "support/intern.h"

namespace sail {

// Emit textual LLVM IR for the given SModule. Returns the .ll source.
std::string emit_llvm(const SModule &module, Interner &interner);

}  // namespace sail

#endif
