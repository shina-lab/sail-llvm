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
#include <chrono>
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

  // Resolve input files: expand .sail_project files into their member list.
  std::vector<std::string> resolved_inputs;
  for (const auto &p : opts.input_files) {
    bool is_project =
        p.size() >= 13 && p.compare(p.size() - 13, 13, ".sail_project") == 0;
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

  if (diag.has_errors()) {
    diag.print_all();
    return 1;
  }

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
  if (diag.has_errors()) {
    diag.print_all();
    return 1;
  }

  if (opts.parse_only) {
    diag.print_all();
    return 0;
  }

  if (opts.dump_ast) {
    diag.print_all();
    std::string text = ast_dump(files, interner);
    std::string out_path = opts.output_path;
    if (out_path.empty()) {
      std::fwrite(text.data(), 1, text.size(), stdout);
    } else if (!write_file(out_path, text)) {
      std::fprintf(stderr, "sailc: cannot write '%s'\n", out_path.c_str());
      return 1;
    }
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
    diag.print_all(); // print warnings
    return 0;
  }

  if (opts.dump_sema) {
    diag.print_all();
    std::string text = sema_dump(prog, interner);
    std::string out_path = opts.output_path;
    if (out_path.empty()) {
      std::fwrite(text.data(), 1, text.size(), stdout);
    } else if (!write_file(out_path, text)) {
      std::fprintf(stderr, "sailc: cannot write '%s'\n", out_path.c_str());
      return 1;
    }
    return 0;
  }

  // ---- Build SIR ----
  SModule module;
  build_sir(files, prog, interner, diag, &module);
  if (diag.has_errors()) {
    diag.print_all();
    return 1;
  }

  if (opts.dump_sir) {
    diag.print_all(); // print warnings
    std::string text = sir_dump(module, interner);
    std::string out_path = opts.output_path;
    if (out_path.empty()) {
      std::fwrite(text.data(), 1, text.size(), stdout);
    } else if (!write_file(out_path, text)) {
      std::fprintf(stderr, "sailc: cannot write '%s'\n", out_path.c_str());
      return 1;
    }
    return 0;
  }

  // ---- Build llvm::Module from SIR ----
  EmittedModule emitted = emit_llvm(module, interner);
  llvm::Module *mod = emitted.mod.get();

  // Determine output path.
  std::string out = opts.output_path;
  if (out.empty())
    out = "a.out";

  if (opts.emit_ll) {
    std::string s;
    llvm::raw_string_ostream os(s);
    mod->print(os, /*AAW=*/nullptr);
    os.flush();
    if (!write_file(out, s)) {
      std::fprintf(stderr, "sailc: cannot write '%s'\n", out.c_str());
      return 1;
    }
    return 0;
  }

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

  // Decide partition count. Both --emit-obj and the link path use the
  // same parallel codegen — for --emit-obj we merge the partitions back
  // into one relocatable object via `ld -r` after codegen finishes.
  unsigned partitions = std::max(1u, std::thread::hardware_concurrency());

  // ---- Split the module into N partitions ----
  // SplitModule's callback hands us independent llvm::Modules but they
  // share the same LLVMContext. To make codegen lock-free we serialise
  // each partition to bitcode here on the main thread, then have each
  // worker thread reparse it into its own private LLVMContext.
  std::vector<std::string> partition_bitcode;
  if (partitions == 1) {
    // No split: just bitcode the whole module once.
    std::string buf;
    llvm::raw_string_ostream os(buf);
    llvm::WriteBitcodeToFile(*mod, os);
    os.flush();
    partition_bitcode.push_back(std::move(buf));
  } else {
    partition_bitcode.reserve(partitions);
    llvm::SplitModule(
        *mod, partitions,
        [&](std::unique_ptr<llvm::Module> part) {
          std::string buf;
          llvm::raw_string_ostream os(buf);
          llvm::WriteBitcodeToFile(*part, os);
          os.flush();
          partition_bitcode.push_back(std::move(buf));
        },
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

    llvm::TargetOptions topts;
    std::unique_ptr<llvm::TargetMachine> tm(target->createTargetMachine(
        triple, /*CPU=*/"generic", /*Features=*/"", topts, llvm::Reloc::PIC_,
        std::nullopt, llvm::CodeGenOptLevel::Aggressive));
    if (!tm) {
      record_failure("createTargetMachine failed");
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

  if (opts.emit_obj) {
    // Merge the partitions into a single relocatable object file via
    // `ld -r`. The merge is sequential but cheap relative to codegen,
    // so the user still gets the wall-clock win from parallel MC
    // emission while seeing exactly one .o on disk.
    if (obj_paths.size() == 1) {
      std::remove(out.c_str());
      if (obj_paths[0] != out &&
          std::rename(obj_paths[0].c_str(), out.c_str()) != 0) {
        std::fprintf(stderr, "sailc: cannot move object file to '%s'\n",
                     out.c_str());
        return 1;
      }
    } else {
      std::vector<std::string> ld_cmd{"ld", "-r", "-o", out};
      for (const auto &p : obj_paths)
        ld_cmd.push_back(p);
      int rc = run_command(ld_cmd, opts.verbose);
      if (rc != 0) {
        std::fprintf(stderr, "sailc: ld -r merge failed\n");
        return 1;
      }
      if (!opts.verbose) {
        for (const auto &p : obj_paths)
          std::remove(p.c_str());
      }
    }
    return 0;
  }

  if (opts.runtime_lib.empty()) {
    std::fprintf(stderr, "sailc: --rt is required to link a final binary "
                         "(or pass --emit-obj)\n");
    return 1;
  }

  // ---- Link all partition object files together ----
  std::vector<std::string> link_cmd{"clang", "-O3", "-o", out};
  for (const auto &p : obj_paths)
    link_cmd.push_back(p);
  link_cmd.push_back(opts.runtime_lib);
  int rc = run_command(link_cmd, opts.verbose);
  if (rc != 0) {
    std::fprintf(stderr, "sailc: link failed\n");
    return 1;
  }

  // Clean up intermediate object files unless --verbose was set.
  if (!opts.verbose) {
    for (const auto &p : obj_paths)
      std::remove(p.c_str());
  }

  return 0;
}

} // namespace sail
