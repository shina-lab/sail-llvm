#ifndef SAIL_DRIVER_DRIVER_H
#define SAIL_DRIVER_DRIVER_H

#include <string>
#include <vector>

namespace sail {

struct DriverOptions {
  std::vector<std::string> input_files;
  std::string output_path; // empty = stdout
  bool emit_ll = false;    // stop after emitting .ll
  bool emit_obj = false;   // stop after emitting .o
  // Emit the OCaml-Sail-compatible C++ wrapper triple: <out>.h,
  // <out>_wrappers.cpp, and <out>.o. The .o is the same single-file
  // relocatable object --emit-obj produces; the .h declares the
  // user-visible C++ class (name/namespace/bases come from the
  // cpp_class_name / cpp_namespace / cpp_derive_from fields below);
  // the wrappers.cpp glues class methods to the extern "C" symbols in
  // the .o (and provides reverse trampolines for hand-written extern
  // member methods to be called from generated code).
  bool emit_cpp_wrapper = false;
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
  std::string sail_dir;    // Sail library directory (for $include <...>)
  int opt_level = 0;       // -O0/-O1/-O2/-O3
  bool verbose = false;
  bool werror = false; // -Werror: treat warnings as errors
};

// Returns process exit code (0 on success).
int run_driver(const DriverOptions &opts);

} // namespace sail

#endif
