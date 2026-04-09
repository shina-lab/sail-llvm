#ifndef SAIL_DRIVER_DIAG_H
#define SAIL_DRIVER_DIAG_H

#include <format>
#include <string>
#include <utility>
#include <vector>

#include "support/source_manager.h"

namespace sail {

enum class DiagLevel : u8 { Error, Warning };

// A secondary-span attached to a primary error. Used for "previously
// defined here", "see also", and similar follow-up location pointers
// that turn a one-liner into a real story the user can act on.
struct DiagNote {
  SourceLoc loc;
  std::string message;
};

struct Diagnostic {
  DiagLevel level = DiagLevel::Error;
  SourceLoc loc;
  std::string message;
  std::vector<DiagNote> notes;
};

class DiagEngine;

// RAII builder returned by DiagEngine::error. Holds a Diagnostic by
// value, lets the caller chain `.note(loc, fmt, ...)` to attach
// secondary spans, and on destruction commits the assembled diag
// into the engine. The temporary's lifetime extends through the
// chained calls (C++ full-expression rule), so a single statement
// like
//
//   diag_.error(loc, "redefinition of '{}'", name)
//        .note(prior, "previously defined here");
//
// reads naturally and stays a single push into the engine's vector.
// Move-only — the destructor of any moved-from instance is a no-op.
class DiagBuilder {
public:
  DiagBuilder(DiagEngine *e, Diagnostic d) : e_(e), d_(std::move(d)) {}
  ~DiagBuilder();
  DiagBuilder(DiagBuilder &&o) noexcept : e_(o.e_), d_(std::move(o.d_)) {
    o.e_ = nullptr;
  }
  DiagBuilder(const DiagBuilder &) = delete;
  DiagBuilder &operator=(const DiagBuilder &) = delete;
  DiagBuilder &operator=(DiagBuilder &&) = delete;

  template <typename... Args>
  DiagBuilder &note(SourceLoc loc, std::format_string<Args...> fmt,
                    Args &&...args) {
    d_.notes.push_back(
        {loc, std::format(fmt, std::forward<Args>(args)...)});
    return *this;
  }

private:
  DiagEngine *e_;
  Diagnostic d_;
};

class DiagEngine {
public:
  explicit DiagEngine(SourceManager *sm) : sm_(sm) {}

  // std::format-style error reporting. Compile-time-checked format
  // string, runs through std::vformat so a 26-call-site signature
  // collapses to one templated entry. The DiagBuilder return value
  // commits the diag on destruction; callers that don't need notes
  // get the same single-statement shape they had before.
  template <typename... Args>
  DiagBuilder error(SourceLoc loc, std::format_string<Args...> fmt,
                    Args &&...args) {
    return DiagBuilder(
        this, Diagnostic{DiagLevel::Error, loc,
                         std::format(fmt, std::forward<Args>(args)...), {}});
  }

  template <typename... Args>
  DiagBuilder warning(SourceLoc loc, std::format_string<Args...> fmt,
                      Args &&...args) {
    return DiagBuilder(
        this, Diagnostic{DiagLevel::Warning, loc,
                         std::format(fmt, std::forward<Args>(args)...), {}});
  }

  // Promote all warnings to errors. Called when --Werror is set.
  void set_warnings_as_errors() { werror_ = true; }

  bool has_errors() const {
    for (const auto &d : diags_)
      if (d.level == DiagLevel::Error)
        return true;
    return false;
  }

  bool has_warnings() const {
    for (const auto &d : diags_)
      if (d.level == DiagLevel::Warning)
        return true;
    return false;
  }

  void print_all() const;

  // Append every diagnostic from `other` into this engine, preserving
  // level. Used by the driver to fan results from per-file worker
  // DiagEngines back into the global one under a mutex.
  void absorb(const DiagEngine &other) {
    for (const auto &d : other.diags_)
      diags_.push_back(d);
  }

  // Internal entry point used by DiagBuilder's destructor.
  void commit_(Diagnostic d) {
    if (werror_ && d.level == DiagLevel::Warning)
      d.level = DiagLevel::Error;
    diags_.push_back(std::move(d));
  }

private:
  SourceManager *sm_;
  std::vector<Diagnostic> diags_;
  bool werror_ = false;
};

inline DiagBuilder::~DiagBuilder() {
  if (e_)
    e_->commit_(std::move(d_));
}

} // namespace sail

#endif
