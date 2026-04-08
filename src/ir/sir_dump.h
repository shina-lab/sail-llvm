#ifndef SAIL_IR_SIR_DUMP_H
#define SAIL_IR_SIR_DUMP_H

#include <string>

#include "ir/sir.h"
#include "support/intern.h"
#include "support/source_manager.h"

namespace sail {

// Render the SModule as a human-readable text dump. Used by the
// driver's --dump-sir flag for debugging — covers function names,
// SIR-level parameter and return types, instructions with their
// opcodes / operands / payload, plus the extern table and the
// register table. Not stable; format is for human consumption.
//
// If `sm` is non-null, instructions with a valid SourceLoc get a
// trailing `; path:line:col` annotation. Pass nullptr (or omit) to
// keep dumps diff-friendly across source-location changes.
std::string sir_dump(const SModule &m, const Interner &interner,
                     const SourceManager *sm = nullptr);

} // namespace sail

#endif
