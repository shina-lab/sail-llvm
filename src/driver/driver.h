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
  bool link = true;        // run clang to link a final binary
  bool check_only = false; // parse + typecheck only, no codegen
  bool parse_only = false; // parse only, skip sema and codegen
  bool dump_sir = false;   // print SIR after build_sir, then exit
  bool dump_ast = false;   // print parsed AST and exit
  bool dump_sema = false;  // print elaborated sema program and exit
  std::string runtime_lib; // path to libsail_llvm_rt.a
  int opt_level = 0;       // -O0/-O1/-O2/-O3
  bool verbose = false;
};

// Returns process exit code (0 on success).
int run_driver(const DriverOptions &opts);

} // namespace sail

#endif
