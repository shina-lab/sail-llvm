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
    out_ = "; sail-llvm output\n";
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

    // Global registers. Registers whose Sail type couldn't be lowered
    // (Unit/Unknown) get an i64 placeholder so they're representable
    // in LLVM IR.
    for (const auto &r : module_.registers) {
      SType rt = r.ty;
      if (rt.k == SKind::Unit) rt = st(SKind::FInt, 64);
      out_ += "@";
      out_ += interner_.str(r.name);
      out_ += " = global " + llvm_type(rt) + " zeroinitializer\n";
    }
    if (!module_.registers.empty()) out_ += "\n";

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
    // No forward declarations for user-defined functions: LLVM IR allows
    // calls to functions defined later in the module, and emitting
    // explicit declarations would conflict with the subsequent define.
    out_ += "\n";

    // Function definitions.
    for (const auto &fn : module_.functions) emit_function(fn);
    return out_;
  }

  // Sail's user-defined `main` function becomes `sail_main` so the C
  // runtime's main() can call it. Other names get sanitised so any
  // characters LLVM doesn't allow in unquoted identifiers are mapped
  // to something safe.
  std::string mangle_name(std::string_view name) {
    if (name == "main") return "sail_main";
    std::string out;
    out.reserve(name.size());
    for (char c : name) {
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '_' || c == '$' || c == '.') {
        out += c;
      } else {
        // Escape with $hex
        char buf[8];
        std::snprintf(buf, sizeof(buf), "$%02X", (unsigned char)c);
        out += buf;
      }
    }
    if (out.empty() || (out[0] >= '0' && out[0] <= '9')) {
      out = "_" + out;
    }
    return out;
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
  // ValueId -> LLVM SSA number ("%N"). Allocated only for instructions
  // that actually produce an LLVM value, so we never leave gaps in the
  // unnamed-value sequence.
  std::unordered_map<ValueId, uint32_t> llvm_num_;
  uint32_t next_llvm_num_ = 0;

  uint32_t llvm_num_for(ValueId v) {
    auto it = llvm_num_.find(v);
    if (it != llvm_num_.end()) return it->second;
    uint32_t n = next_llvm_num_++;
    llvm_num_[v] = n;
    return n;
  }
  // Pre-bind a value to a specific LLVM number (used for parameters and
  // for instructions that emit a result).
  uint32_t alloc_llvm_num(ValueId v) {
    uint32_t n = next_llvm_num_++;
    llvm_num_[v] = n;
    return n;
  }

  // Returns true if the instruction emits an SSA value with a single
  // pre-allocatable %N. Multi-step instructions like MakeTuple manage
  // their own numbering.
  static bool produces_value(const SInstr &i) {
    switch (i.k) {
      case IKind::ConstUnit:
      case IKind::Ret:
      case IKind::Store:
      case IKind::RegStore:
      case IKind::Br:
      case IKind::CondBr:
      case IKind::Label:
      case IKind::MakeTuple:
        return false;
      case IKind::Call:
        return i.ty.k != SKind::Unit;
      default:
        return i.result != kInvalidValue;
    }
  }

  void emit_function(const SFunction &fn) {
    std::string name = mangle_name(interner_.str(fn.name));
    out_ += "define " + llvm_type(fn.return_ty) + " @" + name + "(";
    value_ty_.clear();
    llvm_num_.clear();
    next_llvm_num_ = 0;
    for (size_t i = 0; i < fn.param_tys.size(); i++) {
      if (i) out_ += ", ";
      ValueId vid = ValueId(i);
      uint32_t n = alloc_llvm_num(vid);
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%s %%%u", llvm_type(fn.param_tys[i]).c_str(), n);
      out_ += buf;
      value_ty_[vid] = fn.param_tys[i];
    }
    out_ += ") {\nentry:\n";

    // Hoist entry-block allocas to the start. Unit-typed slots are
    // promoted to i64 placeholders so the IR is well-formed.
    for (const auto &a : fn.entry_allocas) {
      SType aty = a.ty;
      if (aty.k == SKind::Unit) aty = st(SKind::FInt, 64);
      value_ty_[a.result] = aty;
      uint32_t n = alloc_llvm_num(a.result);
      out_ += "  %" + std::to_string(n) + " = alloca " + llvm_type(aty) + "\n";
    }

    // Track whether the current block has been terminated. After a Ret/
    // Br/CondBr we drop all subsequent instructions until the next
    // Label, since LLVM rejects multiple terminators per block.
    bool block_terminated = false;
    bool any_block = false;  // any user label seen yet

    for (const auto &ins : fn.instrs) {
      if (ins.k == IKind::Label) {
        // If the previous block hasn't been terminated, emit a br to
        // make it well-formed.
        if (!block_terminated) {
          out_ += "  br label %bb" + std::to_string(ins.int_val) + "\n";
        }
        emit_instr(ins);
        block_terminated = false;
        any_block = true;
        continue;
      }
      if (block_terminated) {
        // Skip unreachable code (and don't allocate an LLVM number for
        // its result either, so numbering stays consistent).
        if (ins.result != kInvalidValue) value_ty_[ins.result] = ins.ty;
        continue;
      }
      if (ins.result != kInvalidValue) value_ty_[ins.result] = ins.ty;
      if (produces_value(ins)) alloc_llvm_num(ins.result);
      emit_instr(ins);
      if (ins.k == IKind::Ret || ins.k == IKind::Br ||
          ins.k == IKind::CondBr) {
        block_terminated = true;
      }
    }
    bool emitted_terminator = block_terminated;
    (void)any_block;
    if (!emitted_terminator) {
      out_ += "  ret " + llvm_type(fn.return_ty);
      if (fn.return_ty.k == SKind::Unit) out_ += "\n";
      else out_ += " 0\n";
    }
    out_ += "}\n\n";
  }

  std::string val_ref(ValueId v) {
    auto it = llvm_num_.find(v);
    if (it == llvm_num_.end()) {
      // Unknown value — emit `undef` so the IR is at least syntactically
      // valid even when an upstream lowering produced kInvalidValue.
      return "undef";
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%%%u", it->second);
    return buf;
  }

  const char *binop_mnemonic(IKind k) {
    switch (k) {
      case IKind::Add: return "add";
      case IKind::Sub: return "sub";
      case IKind::Mul: return "mul";
      case IKind::SDiv: return "sdiv";
      case IKind::SRem: return "srem";
      case IKind::Shl: return "shl";
      case IKind::LShr: return "lshr";
      case IKind::AShr: return "ashr";
      case IKind::And: return "and";
      case IKind::Or: return "or";
      case IKind::Xor: return "xor";
      default: return "?";
    }
  }

  const char *icmp_pred(IKind k) {
    switch (k) {
      case IKind::ICmpEq: return "eq";
      case IKind::ICmpNe: return "ne";
      case IKind::ICmpSLt: return "slt";
      case IKind::ICmpSLe: return "sle";
      case IKind::ICmpSGt: return "sgt";
      case IKind::ICmpSGe: return "sge";
      case IKind::ICmpULt: return "ult";
      case IKind::ICmpULe: return "ule";
      case IKind::ICmpUGt: return "ugt";
      case IKind::ICmpUGe: return "uge";
      default: return "?";
    }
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
        break;
      case IKind::ConstStr: {
        auto it = str_pool_.find(i.str_val.id);
        if (it == str_pool_.end()) break;
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "  %s = getelementptr inbounds i8, ptr @%s, i64 0\n",
                      val_ref(i.result).c_str(),
                      it->second.global_name.c_str());
        out_ += buf;
        break;
      }
      case IKind::Add: case IKind::Sub: case IKind::Mul:
      case IKind::SDiv: case IKind::SRem: case IKind::Shl:
      case IKind::LShr: case IKind::AShr: case IKind::And:
      case IKind::Or: case IKind::Xor: {
        out_ += "  " + val_ref(i.result) + " = " + binop_mnemonic(i.k) + " " +
                llvm_type(i.ty) + " " + val_ref(i.args[0]) + ", " +
                val_ref(i.args[1]) + "\n";
        break;
      }
      case IKind::ICmpEq: case IKind::ICmpNe:
      case IKind::ICmpSLt: case IKind::ICmpSLe:
      case IKind::ICmpSGt: case IKind::ICmpSGe:
      case IKind::ICmpULt: case IKind::ICmpULe:
      case IKind::ICmpUGt: case IKind::ICmpUGe: {
        // Operand type comes from the args, not from the result type (which is i1).
        auto vt = value_ty_.find(i.args[0]);
        SType arg_ty = vt != value_ty_.end() ? vt->second : st(SKind::FInt, 64);
        out_ += "  " + val_ref(i.result) + " = icmp " + icmp_pred(i.k) + " " +
                llvm_type(arg_ty) + " " + val_ref(i.args[0]) + ", " +
                val_ref(i.args[1]) + "\n";
        break;
      }
      case IKind::Neg: {
        auto vt = value_ty_.find(i.args[0]);
        SType ty = vt != value_ty_.end() ? vt->second : st(SKind::FInt, 64);
        out_ += "  " + val_ref(i.result) + " = sub " + llvm_type(ty) + " 0, " +
                val_ref(i.args[0]) + "\n";
        break;
      }
      case IKind::Not: {
        // i1 not: xor with 1
        auto vt = value_ty_.find(i.args[0]);
        SType ty = vt != value_ty_.end() ? vt->second : st(SKind::Bool);
        const char *mask = ty.k == SKind::Bool ? "1" : "-1";
        out_ += "  " + val_ref(i.result) + " = xor " + llvm_type(ty) + " " +
                val_ref(i.args[0]) + ", " + mask + "\n";
        break;
      }
      case IKind::Call: {
        std::string callee = mangle_name(interner_.str(i.callee));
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
      case IKind::ZExt:
      case IKind::SExt:
      case IKind::Trunc: {
        auto vt = value_ty_.find(i.args[0]);
        SType src_ty = vt != value_ty_.end() ? vt->second : st(SKind::FInt, 64);
        const char *op = i.k == IKind::ZExt ? "zext"
                       : i.k == IKind::SExt ? "sext"
                                            : "trunc";
        out_ += "  " + val_ref(i.result) + " = " + op + " " + llvm_type(src_ty) +
                " " + val_ref(i.args[0]) + " to " + llvm_type(i.ty) + "\n";
        break;
      }
      case IKind::Alloca:
        // Already emitted in entry hoisting; skip here.
        break;
      case IKind::Store: {
        // args[0] = ptr, args[1] = val. If the value is missing or
        // has Unit type, fall back to a zero literal of the slot
        // type so the IR is well-formed.
        auto vt = value_ty_.find(i.args[1]);
        SType vty = vt != value_ty_.end() ? vt->second : i.ty;
        if (vty.k == SKind::Unit) vty = i.ty;
        if (vty.k == SKind::Unit) vty = st(SKind::FInt, 64);
        std::string vref = val_ref(i.args[1]);
        if (vref == "undef" || vty.k == SKind::Unit) vref = "0";
        out_ += "  store " + llvm_type(vty) + " " + vref +
                ", ptr " + val_ref(i.args[0]) + "\n";
        break;
      }
      case IKind::Load: {
        SType lty = i.ty;
        if (lty.k == SKind::Unit) lty = st(SKind::FInt, 64);
        // Update value_ty_ so subsequent uses see the substituted type.
        value_ty_[i.result] = lty;
        out_ += "  " + val_ref(i.result) + " = load " + llvm_type(lty) +
                ", ptr " + val_ref(i.args[0]) + "\n";
        break;
      }
      case IKind::Br: {
        out_ += "  br label %bb" + std::to_string(i.int_val) + "\n";
        break;
      }
      case IKind::CondBr: {
        out_ += "  br i1 " + val_ref(i.args[0]) + ", label %bb" +
                std::to_string(i.int_val) + ", label %bb" +
                std::to_string(i.int_val2) + "\n";
        break;
      }
      case IKind::Label: {
        out_ += "bb" + std::to_string(i.int_val) + ":\n";
        break;
      }
      case IKind::MakeTuple: {
        // Build the tuple by chaining insertvalue from undef. We allocate
        // numbers strictly in source order; the result of the LAST
        // insertvalue is the SIR ValueId for the tuple.
        std::string ttext = llvm_type(i.ty);
        std::string prev = "undef";
        uint32_t last_n = 0;
        for (uint32_t k = 0; k < i.args.size(); k++) {
          auto vt = value_ty_.find(i.args[k]);
          SType ety = vt != value_ty_.end() ? vt->second
                                            : st(SKind::FInt, 64);
          uint32_t n = next_llvm_num_++;
          last_n = n;
          char b[16];
          std::snprintf(b, sizeof(b), "%%%u", n);
          std::string lhs = b;
          out_ += "  " + lhs + " = insertvalue " + ttext + " " + prev +
                  ", " + llvm_type(ety) + " " + val_ref(i.args[k]) + ", " +
                  std::to_string(k) + "\n";
          prev = lhs;
        }
        // Bind the SIR result ValueId to the last LLVM number.
        llvm_num_[i.result] = last_n;
        break;
      }
      case IKind::RegLoad: {
        out_ += "  " + val_ref(i.result) + " = load " + llvm_type(i.ty) +
                ", ptr @" + std::string(interner_.str(i.str_val)) + "\n";
        break;
      }
      case IKind::RegStore: {
        out_ += "  store " + llvm_type(i.ty) + " " + val_ref(i.args[0]) +
                ", ptr @" + std::string(interner_.str(i.str_val)) + "\n";
        break;
      }
      case IKind::TupleField: {
        auto vt = value_ty_.find(i.args[0]);
        SType src_ty = vt != value_ty_.end() ? vt->second : st(SKind::Unit);
        out_ += "  " + val_ref(i.result) + " = extractvalue " +
                llvm_type(src_ty) + " " + val_ref(i.args[0]) + ", " +
                std::to_string(i.int_val) + "\n";
        break;
      }
      default:
        break;
    }
  }
};

}  // namespace

std::string emit_llvm(const SModule &module, Interner &interner) {
  Lowerer l(module, interner);
  return l.run();
}

}  // namespace sail
