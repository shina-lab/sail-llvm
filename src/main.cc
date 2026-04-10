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
      "  --emit-obj      emit object archive (.a) and stop\n"
      "  --emit-cpp-wrapper\n"
      "                  emit OCaml-Sail-compatible C++ class wrapper\n"
      "                  (writes <out>.h, <out>_wrappers.cpp, <out>.a)\n"
      "  --cpp-class-name <id>\n"
      "                  C++ class name for --emit-cpp-wrapper (default 'Model')\n"
      "  --cpp-namespace <id>\n"
      "                  C++ namespace name for --emit-cpp-wrapper (default 'model')\n"
      "  --cpp-derive-from <list>\n"
      "                  comma-separated base classes, e.g. 'public Base, private B2'\n"
      "  --dump-sir      print SIR text after build and stop\n"
      "  --dump-ast      print parsed AST and stop\n"
      "  --dump-sema     print elaborated sema program and stop\n"
      "  --rt <lib>      path to libsail_llvm_rt.a (required for linking)\n"
      "  -Werror         treat warnings as errors\n"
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
    } else if (a == "--emit-cpp-wrapper") {
      opts.emit_cpp_wrapper = true;
    } else if (a == "--cpp-class-name" && i + 1 < argc) {
      opts.cpp_class_name = argv[++i];
    } else if (a == "--cpp-namespace" && i + 1 < argc) {
      opts.cpp_namespace = argv[++i];
    } else if (a == "--cpp-derive-from" && i + 1 < argc) {
      opts.cpp_derive_from = argv[++i];
    } else if (a == "--cpp-header-include" && i + 1 < argc) {
      opts.cpp_header_includes.push_back(argv[++i]);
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
    } else if (a == "--sail-dir" && i + 1 < argc) {
      opts.sail_dir = argv[++i];
    } else if (a == "-v" || a == "--verbose") {
      opts.verbose = true;
    } else if (a == "-Werror") {
      opts.werror = true;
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
