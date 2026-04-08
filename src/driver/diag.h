#ifndef SAIL_DRIVER_DIAG_H
#define SAIL_DRIVER_DIAG_H

#include <string>
#include <vector>

#include "support/source_manager.h"

namespace sail {

struct Diagnostic {
  SourceLoc loc;
  std::string message;
};

class DiagEngine {
public:
  explicit DiagEngine(SourceManager *sm) : sm_(sm) {}

  void error(SourceLoc loc, std::string msg) {
    diags_.push_back({loc, std::move(msg)});
  }

  bool has_errors() const { return !diags_.empty(); }

  void print_all() const;

  // Append every diagnostic from `other` into this engine, preserving
  // level. Used by the driver to fan results from per-file worker
  // DiagEngines back into the global one under a mutex.
  void absorb(const DiagEngine &other) {
    for (const auto &d : other.diags_)
      diags_.push_back(d);
  }

private:
  SourceManager *sm_;
  std::vector<Diagnostic> diags_;
};

} // namespace sail

#endif
