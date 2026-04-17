#ifndef SAIL_IR_SIR_BUILD_H
#define SAIL_IR_SIR_BUILD_H

#include "ast/ast.h"
#include "codegen/cpp_abi.h"
#include "driver/diag.h"
#include "ir/sir.h"
#include "sema/type_check.h"
#include "support/config_store.h"
#include "support/intern.h"

namespace sail {

void build_sir(const ElaboratedProgram &prog, Interner &interner,
               DiagEngine &diag, const ConfigStore &config, SModule *out,
               CppAbiMetadata *cpp_abi);

} // namespace sail

#endif
