#ifndef SAIL_CODEGEN_CPP_EMIT_H
#define SAIL_CODEGEN_CPP_EMIT_H

// OCaml-Sail-compatible C++ wrapper emitter.
//
// Given an SModule and a class-metadata triple (name / namespace /
// derive-from), produce a single header that sits alongside the
// sailc-compiled .o:
//
//   foo.h — declares `class <Name> : public ModelState, <user bases>
//           { ... }` with inline method definitions that forward into
//           the extern "C" symbols the .o exports, plus reverse
//           trampolines so generated code can call back into
//           hand-written extern member methods.

#include <string>

#include "codegen/cpp_abi.h"
#include "ir/sir.h"
#include "support/intern.h"

namespace sail {

struct CppEmitOptions {
  // The C++ class name. Defaults to "Model" to match OCaml Sail.
  std::string class_name = "Model";
  // The C++ namespace the class lives in.
  std::string ns = "model";
  // Optional list of user bases, in declaration order, exactly as a
  // user would type them after the class's `:` (e.g.
  // "public X86PlatformBase, private Trace"). The emitter inserts
  // ModelState as the FIRST base unconditionally so register field
  // access is layout-compatible with the .o, and appends this list
  // afterwards.
  std::string derive_from;
  // Extra #include directives to emit before the namespace block,
  // e.g. "x86-platform-base.h". Each entry is emitted as
  // #include "entry".
  std::vector<std::string> header_includes;
};

// Render the C++ header text. The result is a self-contained
// translation unit suitable for `#include` from user code.
std::string emit_cpp_header(const SModule &mod, const Interner &interner,
                            const CppAbiMetadata &cpp_abi,
                            const CppEmitOptions &opts);

} // namespace sail

#endif
