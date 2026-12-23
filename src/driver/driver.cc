#include "driver/driver.h"

#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_for_each.h>

#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/OptimizationLevel.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/CodeGen.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>
#include <llvm/Transforms/Utils/SplitModule.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "ast/ast_dump.h"
#include "ast/lexer.h"
#include "ast/parser.h"
#include "codegen/cpp_emit.h"
#include "codegen/lower.h"
#include "driver/diag.h"
#include "driver/project_file.h"
#include "ir/sir_build.h"
#include "ir/sir_dump.h"
#include "sema/sema_dump.h"
#include "sema/type_check.h"
#include "support/arena.h"
#include "support/intern.h"
#include "support/source_manager.h"

namespace sail {

namespace {

int run_command(const std::vector<std::string> &argv, bool verbose) {
  std::string cmd;
  for (size_t i = 0; i < argv.size(); i++) {
    if (i)
      cmd += " ";
    cmd += "'" + argv[i] + "'";
  }
  if (verbose)
    std::fprintf(stderr, "+ %s\n", cmd.c_str());
  int rc = std::system(cmd.c_str());
  return rc;
}

bool write_file(const std::string &path, const std::string &content) {
  std::ofstream f(path, std::ios::out | std::ios::binary);
  if (!f)
    return false;
  f << content;
  return true;
}

// Write `content` to `path`, printing a diagnostic and returning 1 on
// failure. The caller can propagate the value as the driver's exit code.
int write_file_or_err(const std::string &path, const std::string &content) {
  if (!write_file(path, content)) {
    std::fprintf(stderr, "sailc: cannot write '%s'\n", path.c_str());
    return 1;
  }
  return 0;
}

// Write a textual dump (--dump-ast / --dump-sema / --dump-sir) to either
// stdout or `out_path`. Returns 0 on success, 1 on write failure — the
// caller propagates the value as the driver's exit code.
int emit_dump(const std::string &text, const std::string &out_path) {
  if (out_path.empty()) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    return 0;
  }
  return write_file_or_err(out_path, text);
}

// Remove the intermediate per-partition object files emitted by parallel
// codegen, unless --verbose was set (in which case we keep them around
// so the user can inspect them).
void cleanup_partition_objs(const std::vector<std::string> &obj_paths,
                            bool verbose) {
  if (verbose)
    return;
  for (const auto &p : obj_paths)
    std::remove(p.c_str());
}

// If `diag` accumulated errors, print them and return true; the caller
// then propagates a failure exit code. Replaces the
// `if (diag.has_errors()) { diag.print_all(); return 1; }` triple that
// guards every pipeline stage.
bool report_if_errors(DiagEngine &diag) {
  if (!diag.has_errors())
    return false;
  diag.print_all();
  return true;
}

llvm::CodeGenOptLevel codegen_opt_level(int o) {
  switch (o) {
  case 0:
    return llvm::CodeGenOptLevel::None;
  case 1:
    return llvm::CodeGenOptLevel::Less;
  case 2:
    return llvm::CodeGenOptLevel::Default;
  default:
    return llvm::CodeGenOptLevel::Aggressive;
  }
}

// Build a TargetMachine for the host target at `opt_level`. Used by both
// the pre-split IR optimization pass and the per-partition codegen
// workers, which all want the same CPU/features/relocation settings —
// keeping the construction in one place keeps the two paths in sync.
std::unique_ptr<llvm::TargetMachine>
make_target_machine(const llvm::Target *target, const llvm::Triple &triple,
                    std::string_view mcpu, int opt_level,
                    std::string *err = nullptr) {
  std::string cpu;
  if (mcpu == "native") {
    cpu = llvm::sys::getHostCPUName().str();
    if (cpu.empty()) {
      if (err)
        *err = "unable to detect host CPU for --mcpu=native";
      return nullptr;
    }
  } else {
    cpu = std::string(mcpu);
  }
  llvm::TargetOptions topts;
  return std::unique_ptr<llvm::TargetMachine>(target->createTargetMachine(
      triple, /*CPU=*/cpu, /*Features=*/"", topts, llvm::Reloc::PIC_,
      std::nullopt, codegen_opt_level(opt_level)));
}

llvm::OptimizationLevel ir_opt_level(int o) {
  switch (o) {
  case 0:
    return llvm::OptimizationLevel::O0;
  case 1:
    return llvm::OptimizationLevel::O1;
  case 2:
    return llvm::OptimizationLevel::O2;
  default:
    return llvm::OptimizationLevel::O3;
  }
}

// Run LLVM's standard per-module IR optimization pipeline at the given
// level on `mod`. We do this once on the whole module before SplitModule
// so inlining and other interprocedural opts see everything; codegen
// then runs in parallel on the post-opt partitions.
void run_ir_opts(llvm::Module &mod, llvm::TargetMachine *tm,
                 llvm::OptimizationLevel level) {
  llvm::LoopAnalysisManager lam;
  llvm::FunctionAnalysisManager fam;
  llvm::CGSCCAnalysisManager cgam;
  llvm::ModuleAnalysisManager mam;

  llvm::PassBuilder pb(tm);
  pb.registerModuleAnalyses(mam);
  pb.registerCGSCCAnalyses(cgam);
  pb.registerFunctionAnalyses(fam);
  pb.registerLoopAnalyses(lam);
  pb.crossRegisterProxies(lam, fam, cgam, mam);

  llvm::ModulePassManager mpm;
  if (level == llvm::OptimizationLevel::O0)
    mpm = pb.buildO0DefaultPipeline(level);
  else
    mpm = pb.buildPerModuleDefaultPipeline(level);
  mpm.run(mod, mam);
}

} // namespace

int run_driver(const DriverOptions &opts) {
  if (opts.input_files.empty()) {
    std::fprintf(stderr, "sailc: no input files\n");
    return 1;
  }

  SourceManager sm;
  Interner interner;
  Arena type_arena;
  DiagEngine diag(&sm);
  if (opts.werror)
    diag.set_warnings_as_errors();

  // Resolve input files: expand .sail_project files into their member list.
  std::vector<std::string> resolved_inputs;
  for (const auto &p : opts.input_files) {
    if (std::string_view(p).ends_with(".sail_project")) {
      std::string err;
      if (!parse_project_file(p, &resolved_inputs, &err)) {
        std::fprintf(stderr, "sailc: %s\n", err.c_str());
        return 1;
      }
    } else {
      resolved_inputs.push_back(p);
    }
  }

  // $include <...> directives in .sail files are currently skipped.
  // Standard library definitions are handled as compiler builtins.

  // Load files.
  std::vector<u32> file_ids;
  for (const auto &p : resolved_inputs) {
    u32 id = sm.load_file(p);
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
      file_ids.begin(), file_ids.end(), [&](u32 fid) {
        DiagEngine local(&sm);
        auto toks = lex_file(sm, fid, interner, local);
        size_t idx = size_t(fid - 1);
        token_streams[idx] = std::move(toks);
        std::lock_guard<std::mutex> lk(diag_mtx);
        diag.absorb(local);
      });

  if (report_if_errors(diag))
    return 1;

  preprocess(token_streams, sm, interner, opts.emit_cpp ? "cpp" : "c", diag);
  if (report_if_errors(diag))
    return 1;

  // ---- Parallel parse ----
  // Each file gets its own arena so threads don't fight over allocations.
  // The Files vector is sized once, so writes by index are race-free.
  std::vector<std::unique_ptr<Arena>> ast_arenas(file_ids.size());
  for (auto &p : ast_arenas)
    p = std::make_unique<Arena>();
  std::vector<File> files(file_ids.size());
  oneapi::tbb::parallel_for(size_t(0), file_ids.size(), [&](size_t i) {
    DiagEngine local(&sm);
    u32 fid = file_ids[i];
    files[i] = parse_file(token_streams[fid - 1], fid, *ast_arenas[i], interner,
                          local);
    std::lock_guard<std::mutex> lk(diag_mtx);
    diag.absorb(local);
  });
  if (report_if_errors(diag))
    return 1;

  if (opts.parse_only) {
    diag.print_all();
    return 0;
  }

  if (opts.dump_ast) {
    diag.print_all();
    return emit_dump(ast_dump(files, interner), opts.output_path);
  }

  // ---- Type check ----
  ElaboratedProgram prog;
  type_check(files, type_arena, interner, diag, opts.config, &prog);
  if (report_if_errors(diag))
    return 1;

  if (opts.check_only) {
    diag.print_all(); // print warnings
    return 0;
  }

  if (opts.dump_sema) {
    diag.print_all();
    return emit_dump(sema_dump(prog, interner), opts.output_path);
  }

  // ---- Build SIR ----
  SModule module;
  CppAbiMetadata cpp_abi;
  build_sir(prog, interner, diag, opts.config, &module, &cpp_abi);
  if (report_if_errors(diag))
    return 1;

  if (opts.dump_sir) {
    diag.print_all(); // print warnings
    // -v / --verbose annotates each instruction with its source loc.
    return emit_dump(sir_dump(module, interner, opts.verbose ? &sm : nullptr),
                     opts.output_path);
  }

  // ---- Build llvm::Module from SIR ----
  EmittedModule emitted =
      emit_llvm(module, interner, sm, &cpp_abi, opts.emit_cpp);
  llvm::Module *mod = emitted.mod.get();

  // Determine output path.
  std::string out = opts.output_path;
  if (out.empty())
    out = "a.out";

  // ---- Initialize native target machinery (idempotent across calls) ----
  llvm::InitializeNativeTarget();
  llvm::InitializeNativeTargetAsmPrinter();
  llvm::InitializeNativeTargetAsmParser();

  // Resolve the host target up front so any error is reported once.
  llvm::Triple triple = mod->getTargetTriple();
  if (triple.getTriple().empty()) {
    triple = llvm::Triple(llvm::sys::getDefaultTargetTriple());
    mod->setTargetTriple(triple);
  }
  std::string lookup_err;
  const llvm::Target *target =
      llvm::TargetRegistry::lookupTarget(triple, lookup_err);
  if (!target) {
    std::fprintf(stderr, "sailc: %s\n", lookup_err.c_str());
    return 1;
  }

  // ---- Run LLVM IR optimization pipeline (-O0/1/2/3) on the whole
  // module before splitting, so inlining and other interprocedural opts
  // see everything. The per-partition codegen below picks up the
  // already-optimized IR. We run this before --emit-ll so that
  // `sailc -O2 --emit-ll` shows the optimized IR.
  {
    std::string tm_err;
    auto opt_tm = make_target_machine(target, triple, opts.mcpu,
                                      opts.opt_level, &tm_err);
    if (!opt_tm) {
      if (tm_err.empty())
        tm_err = "createTargetMachine failed for --mcpu=" + opts.mcpu;
      std::fprintf(stderr, "sailc: %s\n", tm_err.c_str());
      return 1;
    }
    run_ir_opts(*mod, opt_tm.get(), ir_opt_level(opts.opt_level));
  }

  if (opts.emit_ll) {
    std::string s;
    llvm::raw_string_ostream os(s);
    mod->print(os, /*AAW=*/nullptr);
    os.flush();
    if (int rc = write_file_or_err(out, s))
      return rc;
    return 0;
  }

  // Decide partition count. Both --cpp and the link path use the
  // same parallel codegen — for --cpp we merge the partitions back
  // into one relocatable object via `ld -r` after codegen finishes.
  unsigned partitions = std::max(1u, std::thread::hardware_concurrency());

  // ---- Split the module into N partitions ----
  // SplitModule's callback hands us independent llvm::Modules but they
  // share the same LLVMContext. To make codegen lock-free we serialise
  // each partition to bitcode here on the main thread, then have each
  // worker thread reparse it into its own private LLVMContext.
  std::vector<std::string> partition_bitcode;
  auto serialize = [&](llvm::Module &m) {
    std::string buf;
    llvm::raw_string_ostream os(buf);
    llvm::WriteBitcodeToFile(m, os);
    os.flush();
    partition_bitcode.push_back(std::move(buf));
  };
  if (partitions == 1) {
    serialize(*mod);
  } else {
    partition_bitcode.reserve(partitions);
    llvm::SplitModule(
        *mod, partitions,
        [&](std::unique_ptr<llvm::Module> part) { serialize(*part); },
        /*PreserveLocals=*/true);
  }

  // We're done with the original module + context now.
  emitted.mod.reset();
  emitted.ctx.reset();

  // ---- Parallel codegen: each partition → its own .o file ----
  std::vector<std::string> obj_paths(partition_bitcode.size());
  std::atomic<bool> any_failed{false};
  std::mutex err_mtx;
  std::string codegen_err;

  auto record_failure = [&](std::string msg) {
    any_failed = true;
    std::lock_guard<std::mutex> lk(err_mtx);
    if (codegen_err.empty())
      codegen_err = std::move(msg);
  };

  oneapi::tbb::parallel_for(size_t(0), partition_bitcode.size(), [&](size_t i) {
    if (any_failed.load())
      return;

    // Per-thread LLVMContext + reparsed module so codegen is lock-free.
    auto local_ctx = std::make_unique<llvm::LLVMContext>();
    auto bitcode_buf = llvm::MemoryBuffer::getMemBuffer(
        llvm::StringRef(partition_bitcode[i].data(),
                        partition_bitcode[i].size()),
        "partition",
        /*RequiresNullTerminator=*/false);
    auto parsed =
        llvm::parseBitcodeFile(bitcode_buf->getMemBufferRef(), *local_ctx);
    if (!parsed) {
      record_failure("bitcode parse failed");
      return;
    }
    std::unique_ptr<llvm::Module> part = std::move(*parsed);

    std::string tm_err;
    auto tm = make_target_machine(target, triple, opts.mcpu,
                                  opts.opt_level, &tm_err);
    if (!tm) {
      if (tm_err.empty())
        tm_err = "createTargetMachine failed for --mcpu=" + opts.mcpu;
      record_failure(std::move(tm_err));
      return;
    }
    part->setDataLayout(tm->createDataLayout());
    part->setTargetTriple(triple);

    std::string obj_path = out + ".sail." + std::to_string(i) + ".o";
    obj_paths[i] = obj_path;

    std::error_code ec;
    llvm::raw_fd_ostream os(obj_path, ec, llvm::sys::fs::OF_None);
    if (ec) {
      record_failure(ec.message());
      return;
    }

    llvm::legacy::PassManager pm;
    if (tm->addPassesToEmitFile(pm, os, /*DwoOut=*/nullptr,
                                llvm::CodeGenFileType::ObjectFile)) {
      record_failure("addPassesToEmitFile rejected target");
      return;
    }
    pm.run(*part);
    os.flush();
  });

  if (any_failed) {
    std::fprintf(stderr, "sailc: codegen failed: %s\n",
                 codegen_err.empty() ? "(unknown)" : codegen_err.c_str());
    return 1;
  }

  // Helper: collapse the per-partition .o files in `obj_paths` into a
  // single relocatable object at `dest`. Used by both --cpp and
  // --emit-cpp-wrapper. Sequential `ld -r` is cheap relative to
  // codegen so the user still gets the wall-clock win from parallel
  // MC emission while seeing exactly one .o on disk.
  auto merge_partitions_to = [&](const std::string &dest) -> int {
    if (obj_paths.size() == 1) {
      std::remove(dest.c_str());
      if (obj_paths[0] != dest &&
          std::rename(obj_paths[0].c_str(), dest.c_str()) != 0) {
        std::fprintf(stderr, "sailc: cannot move object file to '%s'\n",
                     dest.c_str());
        return 1;
      }
      return 0;
    }
    std::vector<std::string> ld_cmd{"ld", "-r", "-o", dest};
    for (const auto &p : obj_paths)
      ld_cmd.push_back(p);
    int rc = run_command(ld_cmd, opts.verbose);
    if (rc != 0) {
      std::fprintf(stderr, "sailc: ld -r merge failed\n");
      return 1;
    }
    cleanup_partition_objs(obj_paths, opts.verbose);
    return 0;
  };

  if (opts.emit_cpp) {
    // Dual-output mode: <out>.o + <out>.h.
    // The .o is the same merged object --cpp produces; the .h
    // is a self-contained header with inline method definitions and
    // reverse trampolines, written from the SModule by cpp_emit.
    std::string obj_dest = out + ".o";
    std::string hdr_dest = out + ".h";

    if (int rc = merge_partitions_to(obj_dest); rc != 0)
      return rc;

    CppEmitOptions cpp_opts;
    cpp_opts.class_name = opts.cpp_class_name;
    cpp_opts.ns = opts.cpp_namespace;
    cpp_opts.derive_from = opts.cpp_derive_from;
    cpp_opts.header_includes = opts.cpp_header_includes;

    if (int rc = write_file_or_err(hdr_dest,
                                   emit_cpp_header(module, interner, cpp_abi,
                                                   cpp_opts)))
      return rc;
    return 0;
  }

  if (opts.runtime_lib.empty()) {
    std::fprintf(stderr, "sailc: --rt is required to link a final binary "
                         "(or pass --cpp)\n");
    return 1;
  }

  // ---- Link all partition object files together ----
  std::string opt_flag = "-O" + std::to_string(opts.opt_level);
  std::vector<std::string> link_cmd{"clang", opt_flag, "-o", out};
  for (const auto &p : obj_paths)
    link_cmd.push_back(p);
  link_cmd.push_back(opts.runtime_lib);
  int rc = run_command(link_cmd, opts.verbose);
  if (rc != 0) {
    std::fprintf(stderr, "sailc: link failed\n");
    return 1;
  }

  cleanup_partition_objs(obj_paths, opts.verbose);
  // Print any accumulated warnings even on successful compilation.
  diag.print_all();
  return 0;
}

} // namespace sail
