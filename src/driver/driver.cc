#include "driver/driver.h"

#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_for_each.h>

#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Object/ArchiveWriter.h>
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
#include <sstream>
#include <thread>
#include <unordered_set>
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
                    int opt_level) {
  llvm::TargetOptions topts;
  return std::unique_ptr<llvm::TargetMachine>(target->createTargetMachine(
      triple, /*CPU=*/"generic", /*Features=*/"", topts, llvm::Reloc::PIC_,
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

// Resolve `$include <name>` directives in Sail source files by scanning
// the file text for the directive and returning the resolved file paths.
// Angle-bracket includes resolve relative to the Sail library directory
// (`sail_dir/lib/`); quoted includes resolve relative to the including
// file's directory.
static std::vector<std::string>
resolve_sail_includes(const std::string &file_path, const std::string &source,
                      const std::string &sail_dir,
                      std::unordered_set<std::string> &seen) {
  std::vector<std::string> result;
  if (!seen.insert(file_path).second)
    return result; // avoid cycles

  std::string_view src(source);
  size_t pos = 0;
  while ((pos = src.find("$include", pos)) != std::string_view::npos) {
    pos += 8; // skip "$include"
    // Skip whitespace.
    while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t'))
      pos++;
    if (pos >= src.size())
      break;

    std::string included_path;
    if (src[pos] == '<') {
      // Angle-bracket: resolve from Sail library directory.
      pos++;
      size_t end = src.find('>', pos);
      if (end == std::string_view::npos)
        break;
      std::string name(src.substr(pos, end - pos));
      pos = end + 1;
      if (!sail_dir.empty())
        included_path = sail_dir + "/lib/" + name;
    } else if (src[pos] == '"') {
      // Quoted: resolve relative to the including file.
      pos++;
      size_t end = src.find('"', pos);
      if (end == std::string_view::npos)
        break;
      std::string name(src.substr(pos, end - pos));
      pos = end + 1;
      // Find directory of the including file.
      size_t slash = file_path.find_last_of('/');
      std::string dir = (slash != std::string::npos)
                            ? file_path.substr(0, slash)
                            : ".";
      included_path = dir + "/" + name;
    } else {
      continue;
    }

    if (included_path.empty())
      continue;

    // Read the included file and recursively resolve its includes.
    std::ifstream f(included_path);
    if (!f)
      continue;
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string inc_source = ss.str();

    // Recursively resolve includes from the included file.
    auto sub_includes = resolve_sail_includes(included_path, inc_source,
                                              sail_dir, seen);
    for (auto &p : sub_includes)
      result.push_back(std::move(p));
    result.push_back(included_path);
  }
  return result;
}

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

  // Auto-detect Sail library directory if not specified.
  std::string sail_dir = opts.sail_dir;
  if (sail_dir.empty()) {
    // Try common locations: SAIL_DIR env, or relative to `sail` binary.
    if (const char *env = std::getenv("SAIL_DIR"))
      sail_dir = env;
    else {
      // Try /home/*/sail/share/sail or /usr/share/sail.
      for (const char *candidate : {
               "/home/ruiu/sail/share/sail", // TODO: detect dynamically
               "/usr/share/sail",
               "/usr/local/share/sail",
           }) {
        std::ifstream probe(std::string(candidate) + "/lib");
        if (probe.good()) {
          sail_dir = candidate;
          break;
        }
      }
    }
  }

  // Resolve $include <...> directives by scanning each source file.
  // Included files are prepended to the file list so they're compiled
  // before files that reference their definitions.
  {
    std::unordered_set<std::string> seen;
    std::vector<std::string> expanded;
    for (const auto &p : resolved_inputs) {
      // Read the file to scan for includes.
      std::ifstream f(p);
      if (!f) {
        expanded.push_back(p);
        continue;
      }
      std::ostringstream ss;
      ss << f.rdbuf();
      auto includes = resolve_sail_includes(p, ss.str(), sail_dir, seen);
      for (auto &inc : includes)
        expanded.push_back(std::move(inc));
      expanded.push_back(p);
    }
    // Deduplicate while preserving order.
    std::unordered_set<std::string> dedup;
    std::vector<std::string> unique;
    for (auto &p : expanded) {
      if (dedup.insert(p).second)
        unique.push_back(std::move(p));
    }
    resolved_inputs = std::move(unique);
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
  type_check(files, type_arena, interner, diag, &prog);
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
  build_sir(prog, interner, diag, &module);
  if (report_if_errors(diag))
    return 1;

  if (opts.dump_sir) {
    diag.print_all(); // print warnings
    // -v / --verbose annotates each instruction with its source loc.
    return emit_dump(sir_dump(module, interner, opts.verbose ? &sm : nullptr),
                     opts.output_path);
  }

  // In wrapper mode, user externs take a state pointer so the
  // wrapper can provide reverse trampolines with `this`. In
  // standalone / emit-obj mode they stay stateless for C compat.
  module.user_externs_take_state = opts.emit_cpp_wrapper;

  // ---- Build llvm::Module from SIR ----
  EmittedModule emitted = emit_llvm(module, interner, sm);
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
    auto opt_tm = make_target_machine(target, triple, opts.opt_level);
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

  // ---- Parallel codegen: each partition → an in-memory .o buffer ----
  std::vector<llvm::SmallVector<char, 0>> obj_bufs(partition_bitcode.size());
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

    auto tm = make_target_machine(target, triple, opts.opt_level);
    if (!tm) {
      record_failure("createTargetMachine failed");
      return;
    }
    part->setDataLayout(tm->createDataLayout());
    part->setTargetTriple(triple);

    llvm::raw_svector_ostream os(obj_bufs[i]);
    llvm::legacy::PassManager pm;
    if (tm->addPassesToEmitFile(pm, os, /*DwoOut=*/nullptr,
                                llvm::CodeGenFileType::ObjectFile)) {
      record_failure("addPassesToEmitFile rejected target");
      return;
    }
    pm.run(*part);
  });

  if (any_failed) {
    std::fprintf(stderr, "sailc: codegen failed: %s\n",
                 codegen_err.empty() ? "(unknown)" : codegen_err.c_str());
    return 1;
  }

  // Bundle the in-memory object buffers into an archive (.a) at `dest`.
  auto write_archive_to = [&](const std::string &dest) -> int {
    std::vector<llvm::NewArchiveMember> members;
    for (size_t i = 0; i < obj_bufs.size(); i++) {
      auto buf = llvm::MemoryBuffer::getMemBuffer(
          llvm::StringRef(obj_bufs[i].data(), obj_bufs[i].size()),
          "sail." + std::to_string(i) + ".o",
          /*RequiresNullTerminator=*/false);
      members.emplace_back();
      members.back().Buf = std::move(buf);
      members.back().MemberName =
          members.back().Buf->getBufferIdentifier();
    }
    if (auto err = llvm::writeArchive(
            dest, members, llvm::SymtabWritingMode::NormalSymtab,
            llvm::object::Archive::K_GNU, /*Deterministic=*/true,
            /*Thin=*/false)) {
      std::fprintf(stderr, "sailc: failed to write archive '%s': %s\n",
                   dest.c_str(),
                   llvm::toString(std::move(err)).c_str());
      return 1;
    }
    return 0;
  };

  if (opts.emit_obj) {
    if (int rc = write_archive_to(out); rc != 0)
      return rc;
    return 0;
  }

  if (opts.emit_cpp_wrapper) {
    // Triple-output mode: <out>.a + <out>.h + <out>_wrappers.cpp.
    // The .a is the archive --emit-obj produces; the .h and
    // _wrappers.cpp are textual artifacts written from the SModule
    // by the cpp_emit module.
    std::string obj_dest = out + ".a";
    std::string hdr_dest = out + ".h";
    std::string wrp_dest = out + "_wrappers.cpp";

    if (int rc = write_archive_to(obj_dest); rc != 0)
      return rc;

    CppEmitOptions cpp_opts;
    cpp_opts.class_name = opts.cpp_class_name;
    cpp_opts.ns = opts.cpp_namespace;
    cpp_opts.derive_from = opts.cpp_derive_from;
    cpp_opts.header_includes = opts.cpp_header_includes;
    // Extract the basename from hdr_dest for the wrappers' #include.
    {
      auto pos = hdr_dest.rfind('/');
      cpp_opts.header_filename =
          (pos != std::string::npos) ? hdr_dest.substr(pos + 1) : hdr_dest;
    }

    if (int rc = write_file_or_err(hdr_dest,
                                   emit_cpp_header(module, interner, cpp_opts)))
      return rc;
    if (int rc = write_file_or_err(
            wrp_dest, emit_cpp_wrappers(module, interner, cpp_opts)))
      return rc;
    return 0;
  }

  if (opts.runtime_lib.empty()) {
    std::fprintf(stderr, "sailc: --rt is required to link a final binary "
                         "(or pass --emit-obj)\n");
    return 1;
  }

  // ---- Link via a temporary archive ----
  std::string tmp_archive = out + ".sail.a";
  if (int rc = write_archive_to(tmp_archive); rc != 0)
    return rc;

  std::string opt_flag = "-O" + std::to_string(opts.opt_level);
  std::vector<std::string> link_cmd{
      "clang",  opt_flag,
      "-o",     out,
      "-Wl,--whole-archive", tmp_archive, "-Wl,--no-whole-archive",
      opts.runtime_lib};
  int rc = run_command(link_cmd, opts.verbose);
  if (rc != 0) {
    std::fprintf(stderr, "sailc: link failed\n");
    return 1;
  }

  if (!opts.verbose)
    std::remove(tmp_archive.c_str());
  // Print any accumulated warnings even on successful compilation.
  diag.print_all();
  return 0;
}

} // namespace sail
