#include "driver/driver.h"

#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_for_each.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>

#include "ast/lexer.h"
#include "ast/parser.h"
#include "codegen/lower.h"
#include "driver/diag.h"
#include "driver/project_file.h"
#include "ir/sir_build.h"
#include "sema/type_check.h"
#include "support/arena.h"
#include "support/intern.h"
#include "support/source_manager.h"

namespace sail {

namespace {

int run_command(const std::vector<std::string> &argv, bool verbose) {
  std::string cmd;
  for (size_t i = 0; i < argv.size(); i++) {
    if (i) cmd += " ";
    cmd += "'" + argv[i] + "'";
  }
  if (verbose) std::fprintf(stderr, "+ %s\n", cmd.c_str());
  int rc = std::system(cmd.c_str());
  return rc;
}

bool write_file(const std::string &path, const std::string &content) {
  std::ofstream f(path, std::ios::out | std::ios::binary);
  if (!f) return false;
  f << content;
  return true;
}

}  // namespace

int run_driver(const DriverOptions &opts) {
  if (opts.input_files.empty()) {
    std::fprintf(stderr, "sailc: no input files\n");
    return 1;
  }

  SourceManager sm;
  Interner interner;
  Arena type_arena;
  DiagEngine diag(&sm);

  // Resolve input files: expand .sail_project files into their member list.
  std::vector<std::string> resolved_inputs;
  for (const auto &p : opts.input_files) {
    bool is_project = p.size() >= 13 &&
                      p.compare(p.size() - 13, 13, ".sail_project") == 0;
    if (is_project) {
      std::string err;
      if (!parse_project_file(p, &resolved_inputs, &err)) {
        std::fprintf(stderr, "sailc: %s\n", err.c_str());
        return 1;
      }
    } else {
      resolved_inputs.push_back(p);
    }
  }

  // Load files.
  std::vector<uint32_t> file_ids;
  for (const auto &p : resolved_inputs) {
    uint32_t id = sm.load_file(p);
    if (!id) {
      std::fprintf(stderr, "sailc: cannot read '%s'\n", p.c_str());
      return 1;
    }
    file_ids.push_back(id);
  }

  // ---- Parallel lex (Phase 1: scaffolded; trivially correct on 1 file) ----
  std::vector<std::vector<Token>> token_streams(file_ids.size());
  std::mutex diag_mtx;
  oneapi::tbb::parallel_for_each(
      file_ids.begin(), file_ids.end(), [&](uint32_t fid) {
        DiagEngine local(&sm);
        auto toks = lex_file(sm, fid, interner, local);
        size_t idx = size_t(fid - 1);
        token_streams[idx] = std::move(toks);
        std::lock_guard<std::mutex> lk(diag_mtx);
        for (const auto &d : local.diags()) {
          if (d.level == DiagLevel::Error) diag.error(d.loc, d.message);
          else if (d.level == DiagLevel::Warning) diag.warning(d.loc, d.message);
          else diag.note(d.loc, d.message);
        }
      });

  if (diag.has_errors()) {
    diag.print_all();
    return 1;
  }

  // ---- Parallel parse ----
  // Each file gets its own arena so threads don't fight over allocations.
  // The Files vector is sized once, so writes by index are race-free.
  std::vector<std::unique_ptr<Arena>> ast_arenas(file_ids.size());
  for (auto &p : ast_arenas) p = std::make_unique<Arena>();
  std::vector<File> files(file_ids.size());
  oneapi::tbb::parallel_for(
      size_t(0), file_ids.size(), [&](size_t i) {
        DiagEngine local(&sm);
        uint32_t fid = file_ids[i];
        files[i] = parse_file(token_streams[fid - 1], fid, *ast_arenas[i],
                              interner, local);
        std::lock_guard<std::mutex> lk(diag_mtx);
        for (const auto &d : local.diags()) {
          if (d.level == DiagLevel::Error) diag.error(d.loc, d.message);
          else if (d.level == DiagLevel::Warning) diag.warning(d.loc, d.message);
          else diag.note(d.loc, d.message);
        }
      });
  if (diag.has_errors()) {
    diag.print_all();
    return 1;
  }

  if (opts.parse_only) {
    diag.print_all();
    return 0;
  }

  // ---- Type check ----
  ElaboratedProgram prog;
  type_check(files, type_arena, interner, diag, &prog);
  if (diag.has_errors()) {
    diag.print_all();
    return 1;
  }

  if (opts.check_only) {
    diag.print_all();  // print warnings
    return 0;
  }

  // ---- Build SIR ----
  SModule module;
  build_sir(files, prog, interner, diag, &module);
  if (diag.has_errors()) {
    diag.print_all();
    return 1;
  }

  // ---- Emit LLVM IR ----
  std::string ll = emit_llvm(module, interner);

  // Determine output path.
  std::string out = opts.output_path;
  if (out.empty()) out = "a.out";

  // Helper file paths.
  std::string ll_path = out + ".ll";
  std::string obj_path = out + ".o";

  if (opts.emit_ll) {
    if (!write_file(out.empty() ? "-" : out, ll)) {
      std::fprintf(stderr, "sailc: cannot write '%s'\n", out.c_str());
      return 1;
    }
    return 0;
  }
  if (!write_file(ll_path, ll)) {
    std::fprintf(stderr, "sailc: cannot write '%s'\n", ll_path.c_str());
    return 1;
  }

  // ---- Run llc to produce an object file ----
  int rc = run_command({"llc", "-O3", "-filetype=obj", "-relocation-model=pic",
                        "-o", obj_path, ll_path},
                       opts.verbose);
  if (rc != 0) {
    std::fprintf(stderr, "sailc: llc failed\n");
    return 1;
  }

  if (opts.emit_obj) return 0;

  if (opts.runtime_lib.empty()) {
    std::fprintf(stderr,
                 "sailc: --rt is required to link a final binary "
                 "(or pass --emit-obj)\n");
    return 1;
  }

  // ---- Link ----
  std::vector<std::string> link_cmd{"clang", "-O3", "-o", out, obj_path,
                                    opts.runtime_lib};
  rc = run_command(link_cmd, opts.verbose);
  if (rc != 0) {
    std::fprintf(stderr, "sailc: link failed\n");
    return 1;
  }

  return 0;
}

}  // namespace sail
