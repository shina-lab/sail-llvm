#ifndef SAIL_DRIVER_DRIVER_H
#define SAIL_DRIVER_DRIVER_H

#include <string>
#include <vector>

namespace sail {

struct DriverOptions {
  std::vector<std::string> input_files;
  std::string output_path;     // empty = stdout
  bool emit_ll = false;        // stop after emitting .ll
  bool emit_obj = false;       // stop after emitting .o
  bool link = true;            // run clang to link a final binary
  std::string runtime_lib;     // path to libsail_llvm_rt.a
  bool verbose = false;
};

// Returns process exit code (0 on success).
int run_driver(const DriverOptions &opts);

}  // namespace sail

#endif
