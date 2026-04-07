#ifndef SAIL_IR_SIR_BUILD_H
#define SAIL_IR_SIR_BUILD_H

#include "ast/ast.h"
#include "driver/diag.h"
#include "ir/sir.h"
#include "sema/type_check.h"
#include "support/intern.h"

namespace sail {

void build_sir(const std::vector<File> &files, const ElaboratedProgram &prog,
               Interner &interner, DiagEngine &diag, SModule *out);

}  // namespace sail

#endif
