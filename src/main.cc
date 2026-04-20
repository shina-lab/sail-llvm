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
      "  --cpp           emit .o + OCaml-Sail-compatible C++ header (.h)\n"
      "  --cpp-class-name <id>\n"
      "                  C++ class name for --cpp (default 'Model')\n"
      "  --cpp-namespace <id>\n"
      "                  C++ namespace name for --cpp (default 'model')\n"
      "  --cpp-derive-from <list>\n"
      "                  comma-separated base classes, e.g. 'public Base, private B2'\n"
      "  --c-header-include <file>\n"
      "                  extra #include for the generated header\n"
      "  -D <key>=<val>  define an integer `config' value (e.g. -D base.xlen=64)\n"
      "  --dump-sir      print SIR text after build and stop\n"
      "  --dump-ast      print parsed AST and stop\n"
      "  --dump-sema     print elaborated sema program and stop\n"
      "  --rt <lib>      path to libsail_llvm_rt.a (required for linking)\n"
      "  --mcpu <cpu>    LLVM target CPU name (default 'generic'; 'native' autodetects)\n"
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
    } else if (a == "--cpp") {
      opts.emit_cpp = true;
    } else if (a == "--cpp-class-name" && i + 1 < argc) {
      opts.cpp_class_name = argv[++i];
    } else if (a == "--cpp-namespace" && i + 1 < argc) {
      opts.cpp_namespace = argv[++i];
    } else if (a == "--cpp-derive-from" && i + 1 < argc) {
      opts.cpp_derive_from = argv[++i];
    } else if (a == "--c-header-include" && i + 1 < argc) {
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
    } else if (a == "--mcpu" && i + 1 < argc) {
      opts.mcpu = argv[++i];
    } else if (a.rfind("--mcpu=", 0) == 0) {
      opts.mcpu = a.substr(std::string("--mcpu=").size());
      if (opts.mcpu.empty()) {
        std::fprintf(stderr, "sailc: --mcpu expects a non-empty CPU name\n");
        return 1;
      }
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
    } else if (a == "-Werror") {
      opts.werror = true;
    } else if (a.size() >= 2 && a[0] == '-' && a[1] == 'D') {
      // -D key=value  — compile-time integer config. Single-arg form
      // (`-Dbase.xlen=64`) and two-arg form (`-D base.xlen=64`) both work.
      std::string kv = a.substr(2);
      if (kv.empty()) {
        if (i + 1 >= argc) {
          std::fprintf(stderr, "sailc: -D expects key=value\n");
          return 1;
        }
        kv = argv[++i];
      }
      auto eq = kv.find('=');
      if (eq == std::string::npos) {
        std::fprintf(stderr, "sailc: -D expects key=value, got '%s'\n",
                     kv.c_str());
        return 1;
      }
      std::string key = kv.substr(0, eq);
      std::string val_str = kv.substr(eq + 1);
      char *end = nullptr;
      long long v = std::strtoll(val_str.c_str(), &end, 0);
      if (end == val_str.c_str() || *end != '\0') {
        std::fprintf(stderr, "sailc: -D value must be an integer, got '%s'\n",
                     val_str.c_str());
        return 1;
      }
      opts.config.values[std::move(key)] = static_cast<sail::i64>(v);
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
  if (opts.mcpu.empty()) {
    std::fprintf(stderr, "sailc: --mcpu expects a non-empty CPU name\n");
    return 1;
  }
  return sail::run_driver(opts);
}
