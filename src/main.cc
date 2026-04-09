// sailc — sail-llvm compiler driver entry point.

#include <cstdio>
#include <cstring>
#include <string>

#include "driver/driver.h"

namespace {

void print_usage() {
  std::fprintf(
      stderr,
      "usage: sailc [options] <input.sail>...\n"
      "options:\n"
      "  -o <path>       output path\n"
      "  -O0/-O1/-O2/-O3 optimization level (default -O0)\n"
      "  --emit-ll       emit LLVM IR text and stop\n"
      "  --emit-obj      emit object file and stop\n"
      "  --dump-sir      print SIR text after build and stop\n"
      "  --dump-ast      print parsed AST and stop\n"
      "  --dump-sema     print elaborated sema program and stop\n"
      "  --rt <lib>      path to libsail_llvm_rt.a (required for linking)\n"
      "  -v              verbose\n");
}

} // namespace

int main(int argc, char **argv) {
  sail::DriverOptions opts;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "-o" && i + 1 < argc) {
      opts.output_path = argv[++i];
    } else if (a == "--emit-ll") {
      opts.emit_ll = true;
    } else if (a == "--emit-obj") {
      opts.emit_obj = true;
    } else if (a == "--check") {
      opts.check_only = true;
    } else if (a == "--parse-only") {
      opts.parse_only = true;
    } else if (a == "--dump-sir") {
      opts.dump_sir = true;
    } else if (a == "--dump-ast") {
      opts.dump_ast = true;
    } else if (a == "--dump-sema") {
      opts.dump_sema = true;
    } else if (a == "--rt" && i + 1 < argc) {
      opts.runtime_lib = argv[++i];
    } else if (a == "-O0") {
      opts.opt_level = 0;
    } else if (a == "-O1") {
      opts.opt_level = 1;
    } else if (a == "-O2") {
      opts.opt_level = 2;
    } else if (a == "-O3") {
      opts.opt_level = 3;
    } else if (a == "-v" || a == "--verbose") {
      opts.verbose = true;
    } else if (a == "-h" || a == "--help") {
      print_usage();
      return 0;
    } else if (!a.empty() && a[0] == '-') {
      std::fprintf(stderr, "sailc: unknown option '%s'\n", a.c_str());
      return 1;
    } else {
      opts.input_files.push_back(a);
    }
  }
  if (opts.input_files.empty()) {
    print_usage();
    return 1;
  }
  return sail::run_driver(opts);
}
