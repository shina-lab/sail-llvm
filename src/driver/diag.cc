#include "driver/diag.h"

#include <cstdio>

namespace sail {

static const char *level_str(DiagLevel l) {
  switch (l) {
    case DiagLevel::Error: return "error";
    case DiagLevel::Warning: return "warning";
    case DiagLevel::Note: return "note";
  }
  return "?";
}

void DiagEngine::print_all() const {
  for (const auto &d : diags_) {
    if (d.loc.valid()) {
      uint32_t line = 0, col = 0;
      sm_->loc_to_line_col(d.loc, &line, &col);
      std::fprintf(stderr, "%s:%u:%u: %s: %s\n",
                   sm_->path(d.loc.file()).c_str(), line, col,
                   level_str(d.level), d.message.c_str());
    } else {
      std::fprintf(stderr, "%s: %s\n", level_str(d.level), d.message.c_str());
    }
  }
}

}  // namespace sail
