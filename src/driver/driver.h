#ifndef SAIL_DRIVER_DRIVER_H
#define SAIL_DRIVER_DRIVER_H

#include <string>
#include <vector>

#include "support/config_store.h"

namespace sail {

struct DriverOptions {
  std::vector<std::string> input_files;
  std::string output_path; // empty = stdout
  // Compile-time integer config values supplied via `-D key=value`. Read
  // by sema (type-level `config foo.bar` const-eval) and SIR build
  // (value-position `config foo.bar`). Missing keys at either site are
  // a compile error — the previous RV64 hardcoded defaults lived where
  // they didn't belong and have been removed.
  ConfigStore config;
  bool emit_ll = false;    // stop after emitting .ll
  // Emit <out>.o + <out>.h. The .o is a single relocatable object;
  // the .h declares the OCaml-Sail-compatible C++ class with inline
  // method definitions and reverse trampolines for hand-written
  // extern member methods.
  bool emit_cpp = false;
  // C++ class metadata, mirroring OCaml Sail's --cpp-class-name /
  // --cpp-namespace / --cpp-derive-from flags. Defaults match OCaml
  // Sail (sail2/src/sail_c_backend/sail_plugin_c.ml), so existing
  // emulator builds can swap the OCaml backend for sailc with no
  // metadata changes.
  std::string cpp_class_name = "Model";
  std::string cpp_namespace = "model";
  std::string cpp_derive_from; // raw, e.g. "public Foo, private Bar"
  std::vector<std::string> cpp_header_includes; // extra #includes for the header
  bool link = true;        // run clang to link a final binary
  bool check_only = false; // parse + typecheck only, no codegen
  bool parse_only = false; // parse only, skip sema and codegen
  bool dump_sir = false;   // print SIR after build_sir, then exit
  bool dump_ast = false;   // print parsed AST and exit
  bool dump_sema = false;  // print elaborated sema program and exit
  std::string runtime_lib; // path to libsail_llvm_rt.a
  int opt_level = 0;       // -O0/-O1/-O2/-O3
  std::string mcpu = "generic"; // LLVM target CPU name; `native` autodetects
  bool verbose = false;
  bool werror = false; // -Werror: treat warnings as errors
};

// Returns process exit code (0 on success).
int run_driver(const DriverOptions &opts);

} // namespace sail

#endif
