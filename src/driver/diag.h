#ifndef SAIL_DRIVER_DIAG_H
#define SAIL_DRIVER_DIAG_H

#include <format>
#include <string>
#include <utility>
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

  // std::format-style error reporting. Compile-time-checked format
  // string, runs through std::vformat so a 26-call-site signature
  // collapses to one templated entry. Using the variadic form keeps
  // the zero-arg case (error(loc, "expected pattern")) syntactically
  // identical to the old std::string overload.
  template <typename... Args>
  void error(SourceLoc loc, std::format_string<Args...> fmt, Args &&...args) {
    diags_.push_back(
        {loc, std::format(fmt, std::forward<Args>(args)...)});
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
