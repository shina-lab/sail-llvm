#ifndef SAIL_IR_SIR_DUMP_H
#define SAIL_IR_SIR_DUMP_H

#include <string>

#include "ir/sir.h"
#include "support/intern.h"

namespace sail {

// Render the SModule as a human-readable text dump. Used by the
// driver's --dump-sir flag for debugging — covers function names,
// SIR-level parameter and return types, instructions with their
// opcodes / operands / payload, plus the extern table and the
// register table. Not stable; format is for human consumption.
std::string sir_dump(const SModule &m, const Interner &interner);

} // namespace sail

#endif
