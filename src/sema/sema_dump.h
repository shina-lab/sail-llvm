#ifndef SAIL_SEMA_SEMA_DUMP_H
#define SAIL_SEMA_SEMA_DUMP_H

#include <string>

#include "sema/type_check.h"
#include "support/intern.h"

namespace sail {

// Render the elaborated program as a human-readable text dump.
// Used by the driver's --dump-sema flag for debugging the sema
// pass. Covers globals, struct/union/enum registries, register
// table, type aliases, overload sets, bitfields, and let-const
// values. Format is for human consumption only — not stable.
std::string sema_dump(const ElaboratedProgram &prog, const Interner &interner);

} // namespace sail

#endif
