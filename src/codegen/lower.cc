// Phase 1 LLVM IR text emitter.
//
// Module structure:
//   - String literal globals
//   - Extern declarations
//   - Function definitions
//
// Each SInstr lowers to one or two LLVM instructions. Phase 3 expands this
// to handle basic blocks, phis, and the full SIR.

#include "codegen/lower.h"

#include <cstdio>
#include <string>
#include <unordered_map>

#include "codegen/llvm_writer.h"

namespace sail {

namespace {

class Lowerer {
public:
  Lowerer(const SModule &m, Interner &i) : module_(m), interner_(i) {}

  std::string run() {
    out_ = "; sail-llvm Phase 1 output\n";
    out_ += "target triple = \"x86_64-unknown-linux-gnu\"\n\n";

    // String literal pool — each unique ConstStr becomes a global @.str.N.
    collect_strings();
    for (auto &kv : str_pool_) {
      out_ += "@" + kv.second.global_name + " = private unnamed_addr constant [";
      char buf[16];
      std::snprintf(buf, sizeof(buf), "%zu", kv.second.bytes.size() + 1);
      out_ += buf;
      out_ += " x i8] c";
      // Build content with explicit \00 terminator.
      std::string content(kv.second.bytes);
      content.push_back('\0');
      llvm_emit_string_literal(out_, content);
      out_ += "\n";
    }
    out_ += "\n";

    // Extern declarations.
    for (const auto &e : module_.externs) {
      out_ += "declare " + llvm_type(e.ret) + " @";
      out_ += interner_.str(e.name);
      out_ += "(";
      for (size_t i = 0; i < e.params.size(); i++) {
        if (i) out_ += ", ";
        out_ += llvm_type(e.params[i]);
      }
      out_ += ")\n";
    }
    out_ += "\n";

    // Function definitions.
    for (const auto &fn : module_.functions) emit_function(fn);
    return out_;
  }

private:
  const SModule &module_;
  Interner &interner_;
  std::string out_;

  struct StrEntry {
    std::string global_name;
    std::string bytes;
  };
  // key: interned symbol id
  std::unordered_map<uint32_t, StrEntry> str_pool_;
  uint32_t next_str_ = 0;

  void collect_strings() {
    for (const auto &fn : module_.functions) {
      for (const auto &i : fn.instrs) {
        if (i.k == IKind::ConstStr && i.str_val.valid()) {
          if (str_pool_.find(i.str_val.id) == str_pool_.end()) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), ".str.%u", next_str_++);
            StrEntry e;
            e.global_name = buf;
            e.bytes = std::string(interner_.str(i.str_val));
            str_pool_[i.str_val.id] = std::move(e);
          }
        }
      }
    }
  }

  // ValueId -> SType for the current function. Populated as instructions
  // are emitted, used to print correct call-argument types.
  std::unordered_map<ValueId, SType> value_ty_;

  void emit_function(const SFunction &fn) {
    // Choose Sail-callable name. The user-defined `main` becomes
    // `sail_main` so that the C runtime can call it from its own main().
    std::string name(interner_.str(fn.name));
    if (name == "main") name = "sail_main";

    out_ += "define " + llvm_type(fn.return_ty) + " @" + name + "(";
    value_ty_.clear();
    for (size_t i = 0; i < fn.param_tys.size(); i++) {
      if (i) out_ += ", ";
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%s %%%zu", llvm_type(fn.param_tys[i]).c_str(), i);
      out_ += buf;
      value_ty_[ValueId(i)] = fn.param_tys[i];
    }
    out_ += ") {\nentry:\n";

    bool emitted_terminator = false;
    for (const auto &ins : fn.instrs) {
      if (ins.result != kInvalidValue) value_ty_[ins.result] = ins.ty;
      emit_instr(ins);
      if (ins.k == IKind::Ret) {
        emitted_terminator = true;
      }
    }
    if (!emitted_terminator) {
      // Default void return.
      out_ += "  ret " + llvm_type(fn.return_ty);
      if (fn.return_ty.k == SKind::Unit) {
        out_ += "\n";
      } else if (fn.return_ty.k == SKind::Bool) {
        out_ += " 0\n";
      } else {
        out_ += " 0\n";
      }
    }
    out_ += "}\n\n";
  }

  std::string val_ref(ValueId v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%%%u", v);
    return buf;
  }

  void emit_instr(const SInstr &i) {
    switch (i.k) {
      case IKind::ConstInt: {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "  %s = add %s 0, %lld\n",
                      val_ref(i.result).c_str(), llvm_type(i.ty).c_str(),
                      (long long)i.int_val);
        out_ += buf;
        break;
      }
      case IKind::ConstBool: {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "  %s = add i1 0, %d\n",
                      val_ref(i.result).c_str(), i.bool_val ? 1 : 0);
        out_ += buf;
        break;
      }
      case IKind::ConstUnit:
        // Unit is void; no value to emit. Future references skip this.
        break;
      case IKind::ConstStr: {
        auto it = str_pool_.find(i.str_val.id);
        if (it == str_pool_.end()) break;
        char buf[128];
        std::snprintf(buf, sizeof(buf), "  %s = getelementptr inbounds i8, ptr @%s, i64 0\n",
                      val_ref(i.result).c_str(), it->second.global_name.c_str());
        out_ += buf;
        break;
      }
      case IKind::Call: {
        std::string callee(interner_.str(i.callee));
        if (i.ty.k == SKind::Unit) {
          out_ += "  call void @" + callee + "(";
        } else {
          out_ += "  " + val_ref(i.result) + " = call " + llvm_type(i.ty) +
                  " @" + callee + "(";
        }
        for (size_t a = 0; a < i.args.size(); a++) {
          if (a) out_ += ", ";
          auto vt = value_ty_.find(i.args[a]);
          SType arg_ty = vt != value_ty_.end() ? vt->second : st(SKind::Unit);
          out_ += llvm_type(arg_ty) + " " + val_ref(i.args[a]);
        }
        out_ += ")\n";
        break;
      }
      case IKind::Ret: {
        if (i.args.empty()) {
          out_ += "  ret void\n";
        } else {
          out_ += "  ret " + llvm_type(i.ty) + " " + val_ref(i.args[0]) + "\n";
        }
        break;
      }
    }
  }
};

}  // namespace

std::string emit_llvm(const SModule &module, Interner &interner) {
  Lowerer l(module, interner);
  return l.run();
}

}  // namespace sail
