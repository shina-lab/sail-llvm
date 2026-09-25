#ifndef SAIL_IR_SIR_INT_H
#define SAIL_IR_SIR_INT_H

#include "ir/sir.h"

namespace sail {

// Preserve nonnegative integer views before lowering signless i128 values
// to LLVM operations. This does not change Sail's fixed-width integer ABI.
void lower_integer_ops(SModule &module, const Interner &interner);

} // namespace sail

#endif
