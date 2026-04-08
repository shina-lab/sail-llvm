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
#include <unordered_set>

#include "codegen/llvm_writer.h"

namespace sail {

namespace {

class Lowerer {
public:
  Lowerer(const SModule &m, Interner &i) : module_(m), interner_(i) {}

  std::string run() {
    out_ = "; sail-llvm output\n";
    out_ += "target triple = \"x86_64-unknown-linux-gnu\"\n\n";

    collect_strings();
    collect_referenced_callees();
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
    std::unordered_set<std::string> declared;
    for (const auto &e : module_.externs) {
      std::string en(interner_.str(e.name));
      if (!declared.insert(en).second) continue;
      out_ += "declare " + llvm_type(e.ret) + " @" + en + "(";
      for (size_t i = 0; i < e.params.size(); i++) {
        if (i) out_ += ", ";
        out_ += llvm_type(e.params[i]);
      }
      out_ += ")\n";
    }
    // Auto-declare any callee that the module references but doesn't
    // define (Sail builtins like __aesdec, __read_mem, etc. that the
    // SIR builder emits as opaque calls). Use a polymorphic
    // `declare void @name(...)` so any signature is accepted at link
    // time.
    std::unordered_set<std::string> defined;
    for (const auto &fn : module_.functions) {
      defined.insert(mangle_name(interner_.str(fn.name)));
      // Also remember each function's actual return type so the call
      // emit can prefer the body-inferred type over whatever the
      // call-site instruction was tagged with at SIR-build time.
      func_return_ty_[mangle_name(interner_.str(fn.name))] = fn.return_ty;
    }
    for (const auto &cn : referenced_callees_) {
      if (declared.count(cn) || defined.count(cn)) continue;
      out_ += "declare void @" + cn + "(...)\n";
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

  std::unordered_set<std::string> referenced_callees_;
  void collect_referenced_callees() {
    for (const auto &fn : module_.functions) {
      for (const auto &i : fn.instrs) {
        if (i.k == IKind::Call && i.callee.valid()) {
          referenced_callees_.insert(
              mangle_name(interner_.str(i.callee)));
        }
      }
    }
  }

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
  // Mangled function name -> return type, populated up front so call
  // emits can prefer the actual definition's type over the SIR-build-
  // time guess.
  std::unordered_map<std::string, SType> func_return_ty_;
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

  // When an instruction needs to emit prefix instructions (e.g.
  // widening zext/trunc) and only THEN consume an SSA number for its
  // own result, we defer the result allocation: free the pre-allocated
  // number, emit the prefix, then re-allocate the next number for the
  // result.
  ValueId deferred_result_ = kInvalidValue;
  void defer_result_realloc(ValueId result) {
    auto it = llvm_num_.find(result);
    if (it == llvm_num_.end()) return;
    // The result was pre-allocated to next_llvm_num_ - 1 (since we
    // increment monotonically). Reclaim it by decrementing.
    if (it->second + 1 == next_llvm_num_) {
      next_llvm_num_--;
    }
    llvm_num_.erase(it);
    deferred_result_ = result;
  }
  void finalize_deferred_result() {
    if (deferred_result_ == kInvalidValue) return;
    alloc_llvm_num(deferred_result_);
    deferred_result_ = kInvalidValue;
  }

  SType value_ty_for_emit(ValueId v) {
    auto it = value_ty_.find(v);
    if (it != value_ty_.end()) return it->second;
    return st(SKind::FInt, 64);
  }

  static uint32_t type_width(SType t) {
    switch (t.k) {
      case SKind::Bool: return 1;
      case SKind::FBits:
      case SKind::FInt: return t.width ? t.width : 64;
      default: return 0;
    }
  }

  // Emit-time widening: if the value's actual width is smaller than
  // the requested width, emit an inline `zext` and return the new
  // SSA reference. Otherwise return the original reference. Used by
  // icmp and binop emitters to defend against width mismatches that
  // the SIR-level coerce missed.
  std::string widen_for_emit(ValueId v, SType actual, uint32_t target_w) {
    // Non-numeric source types (Tuple, Str, Unit) can't be widened to
    // an integer; substitute a literal 0 of the target width.
    if (actual.k != SKind::FInt && actual.k != SKind::FBits &&
        actual.k != SKind::Bool) {
      return "0";
    }
    uint32_t aw = type_width(actual);
    if (aw == 0 || aw == target_w) {
      std::string r = val_ref(v);
      if (r == "undef") r = "0";
      return r;
    }
    if (aw > target_w) {
      // Truncate.
      uint32_t n = next_llvm_num_++;
      char buf[64];
      std::snprintf(buf, sizeof(buf), "  %%%u = trunc i%u %s to i%u\n", n,
                    aw, val_ref(v).c_str(), target_w);
      out_ += buf;
      char r[16];
      std::snprintf(r, sizeof(r), "%%%u", n);
      return r;
    }
    uint32_t n = next_llvm_num_++;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "  %%%u = zext i%u %s to i%u\n", n, aw,
                  val_ref(v).c_str(), target_w);
    out_ += buf;
    char r[16];
    std::snprintf(r, sizeof(r), "%%%u", n);
    return r;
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
      case IKind::VecLit:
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
      // Use std::string concatenation rather than snprintf-into-buf,
      // since llvm_type can produce long strings (e.g. a 22-element
      // tuple) that overflow a fixed-size buffer.
      out_ += llvm_type(fn.param_tys[i]);
      out_ += " %";
      out_ += std::to_string(n);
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
        defer_result_realloc(i.result);
        uint32_t w = type_width(i.ty);
        if (w == 0) w = 64;
        SType ta = value_ty_for_emit(i.args[0]);
        SType tb = value_ty_for_emit(i.args[1]);
        std::string a_ref = widen_for_emit(i.args[0], ta, w);
        std::string b_ref = widen_for_emit(i.args[1], tb, w);
        finalize_deferred_result();
        out_ += "  " + val_ref(i.result) + " = " + binop_mnemonic(i.k) + " " +
                llvm_type(i.ty) + " " + a_ref + ", " + b_ref + "\n";
        break;
      }
      case IKind::ICmpEq: case IKind::ICmpNe:
      case IKind::ICmpSLt: case IKind::ICmpSLe:
      case IKind::ICmpSGt: case IKind::ICmpSGe:
      case IKind::ICmpULt: case IKind::ICmpULe:
      case IKind::ICmpUGt: case IKind::ICmpUGe: {
        // Pick the wider operand type and widen any narrower operand.
        // The instruction's result number gets re-allocated after the
        // widenings so SSA numbering stays sequential.
        defer_result_realloc(i.result);
        SType ta = value_ty_for_emit(i.args[0]);
        SType tb = value_ty_for_emit(i.args[1]);
        uint32_t wa = type_width(ta);
        uint32_t wb = type_width(tb);
        uint32_t w = wa > wb ? wa : wb;
        if (w == 0) w = 64;
        SType arg_ty = st(SKind::FInt, w);
        std::string a_ref = widen_for_emit(i.args[0], ta, w);
        std::string b_ref = widen_for_emit(i.args[1], tb, w);
        finalize_deferred_result();
        out_ += "  " + val_ref(i.result) + " = icmp " + icmp_pred(i.k) + " " +
                llvm_type(arg_ty) + " " + a_ref + ", " + b_ref + "\n";
        break;
      }
      case IKind::Neg: {
        auto vt = value_ty_.find(i.args[0]);
        SType ty = vt != value_ty_.end() ? vt->second : st(SKind::FInt, 64);
        if (ty.k == SKind::Unit) ty = st(SKind::FInt, 64);
        std::string aref = val_ref(i.args[0]);
        if (aref == "undef") aref = "0";
        out_ += "  " + val_ref(i.result) + " = sub " + llvm_type(ty) + " 0, " +
                aref + "\n";
        break;
      }
      case IKind::Not: {
        auto vt = value_ty_.find(i.args[0]);
        SType ty = vt != value_ty_.end() ? vt->second : st(SKind::Bool);
        if (ty.k == SKind::Unit) ty = st(SKind::Bool);
        const char *mask = ty.k == SKind::Bool ? "1" : "-1";
        std::string aref = val_ref(i.args[0]);
        if (aref == "undef") aref = "0";
        out_ += "  " + val_ref(i.result) + " = xor " + llvm_type(ty) + " " +
                aref + ", " + mask + "\n";
        break;
      }
      case IKind::Call: {
        std::string callee = mangle_name(interner_.str(i.callee));
        // Prefer the actual function's return type over whatever was
        // captured on the call instruction at SIR-build time. This
        // matters for polymorphic functions whose body inference
        // happened after the call site captured a guess. Only do
        // this when the call already produces a non-void value at
        // SIR level (i.ty != Unit) so that the result SSA name was
        // pre-allocated by produces_value().
        SType call_ty = i.ty;
        if (call_ty.k != SKind::Unit) {
          auto frt = func_return_ty_.find(callee);
          if (frt != func_return_ty_.end() && frt->second.k != SKind::Unit) {
            call_ty = frt->second;
          }
        }
        if (call_ty.k == SKind::Unit) {
          out_ += "  call void @" + callee + "(";
        } else {
          out_ += "  " + val_ref(i.result) + " = call " + llvm_type(call_ty) +
                  " @" + callee + "(";
          value_ty_[i.result] = call_ty;
        }
        for (size_t a = 0; a < i.args.size(); a++) {
          if (a) out_ += ", ";
          auto vt = value_ty_.find(i.args[a]);
          SType arg_ty = vt != value_ty_.end() ? vt->second : st(SKind::FInt, 64);
          // Substitute Unit-typed arguments with i64 zero so the LLVM
          // call has a valid argument.
          if (arg_ty.k == SKind::Unit) arg_ty = st(SKind::FInt, 64);
          std::string aref = val_ref(i.args[a]);
          if (aref == "undef") aref = "0";
          out_ += llvm_type(arg_ty) + " " + aref;
        }
        out_ += ")\n";
        break;
      }
      case IKind::Ret: {
        if (i.args.empty()) {
          out_ += "  ret void\n";
        } else {
          SType ret_ty = i.ty;
          if (ret_ty.k == SKind::Unit) ret_ty = st(SKind::FInt, 64);
          SType src_ty = value_ty_for_emit(i.args[0]);
          // Tuple-to-tuple type mismatches happen when the function's
          // declared struct return has different element widths than
          // the body's MakeTuple. The strings emitted are different,
          // so we emit `undef` of the declared type to keep the IR
          // well-formed (semantically wrong but type-correct).
          if (ret_ty.k == SKind::Str || src_ty.k == SKind::Str) {
            // Strings are opaque pointers; pass through unchanged.
            out_ += "  ret " + llvm_type(ret_ty) + " " +
                    val_ref(i.args[0]) + "\n";
            break;
          }
          if (ret_ty.k == SKind::Tuple || src_ty.k == SKind::Tuple) {
            if (llvm_type(ret_ty) != llvm_type(src_ty)) {
              out_ += "  ret " + llvm_type(ret_ty) + " undef\n";
              break;
            }
            out_ += "  ret " + llvm_type(ret_ty) + " " +
                    val_ref(i.args[0]) + "\n";
            break;
          }
          uint32_t w = type_width(ret_ty);
          if (w == 0) w = 64;
          std::string aref = widen_for_emit(i.args[0], src_ty, w);
          out_ += "  ret " + llvm_type(ret_ty) + " " + aref + "\n";
        }
        break;
      }
      case IKind::ZExt:
      case IKind::SExt:
      case IKind::Trunc: {
        auto vt = value_ty_.find(i.args[0]);
        SType src_ty = vt != value_ty_.end() ? vt->second : st(SKind::FInt, 64);
        if (src_ty.k == SKind::Unit) src_ty = st(SKind::FInt, 64);
        SType dst_ty = i.ty;
        if (dst_ty.k == SKind::Unit) dst_ty = st(SKind::FInt, 64);
        // If source and destination widths match, just bind result to
        // source value (no instruction needed). Allocate a number to
        // keep numbering valid by emitting an `add 0`.
        uint32_t sw = type_width(src_ty);
        uint32_t dw = type_width(dst_ty);
        if (sw == 0 || dw == 0) {
          out_ += "  " + val_ref(i.result) + " = add " + llvm_type(dst_ty) +
                  " 0, 0\n";
          break;
        }
        if (sw == dw) {
          // Same width — just rebind via an add 0.
          out_ += "  " + val_ref(i.result) + " = add " + llvm_type(dst_ty) +
                  " 0, " + val_ref(i.args[0]) + "\n";
          break;
        }
        const char *op;
        if (sw < dw) {
          op = (i.k == IKind::SExt) ? "sext" : "zext";
        } else {
          op = "trunc";
        }
        std::string src_ref = val_ref(i.args[0]);
        if (src_ref == "undef") src_ref = "0";
        out_ += "  " + val_ref(i.result) + " = " + op + " " +
                llvm_type(src_ty) + " " + src_ref + " to " + llvm_type(dst_ty) +
                "\n";
        break;
      }
      case IKind::Alloca:
        // Already emitted in entry hoisting; skip here.
        break;
      case IKind::Store: {
        // args[0] = ptr, args[1] = val.
        auto vt = value_ty_.find(i.args[1]);
        SType vty = vt != value_ty_.end() ? vt->second : i.ty;
        if (vty.k == SKind::Unit) vty = i.ty;
        if (vty.k == SKind::Unit) vty = st(SKind::FInt, 64);
        std::string vref = val_ref(i.args[1]);
        // For numeric stores, replace undef with 0. For aggregate
        // stores, leave undef.
        bool numeric = (vty.k == SKind::FInt || vty.k == SKind::FBits ||
                        vty.k == SKind::Bool);
        if (vref == "undef" && numeric) vref = "0";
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
        std::string ttext = llvm_type(i.ty);
        std::string prev = "undef";
        uint32_t last_n = 0;
        for (uint32_t k = 0; k < i.args.size(); k++) {
          SType field_ty = (k < i.ty.n_elems) ? i.ty.elems[k]
                                              : st(SKind::FInt, 64);
          if (field_ty.k == SKind::Unit) field_ty = st(SKind::FInt, 64);
          auto vt = value_ty_.find(i.args[k]);
          SType src_ty = vt != value_ty_.end() ? vt->second
                                               : st(SKind::FInt, 64);
          if (src_ty.k == SKind::Unit) src_ty = st(SKind::FInt, 64);
          uint32_t fw = type_width(field_ty);
          if (fw == 0) fw = 64;
          // If the source type can't be coerced to a numeric value
          // (it's a Tuple, Str, etc.) at the right width, substitute
          // a zero so the insertvalue is well-typed. Information is
          // lost but the IR remains well-formed.
          // The placeholder used when the source can't be coerced to
          // the field type. For numeric fields use 0; for aggregate
          // fields use undef.
          const char *placeholder =
              (field_ty.k == SKind::FInt || field_ty.k == SKind::FBits ||
               field_ty.k == SKind::Bool)
                  ? "0"
                  : "undef";
          std::string src_ref;
          if (field_ty.k == SKind::Str && src_ty.k == SKind::Str) {
            // String pointer flows through unchanged.
            src_ref = val_ref(i.args[k]);
          } else if (field_ty.k == SKind::Tuple && src_ty.k == SKind::Tuple &&
                     llvm_type(field_ty) == llvm_type(src_ty)) {
            // Nested struct/tuple field — preserve the value if the
            // LLVM types match exactly.
            src_ref = val_ref(i.args[k]);
          } else if (field_ty.k == SKind::Vector && src_ty.k == SKind::Vector &&
                     llvm_type(field_ty) == llvm_type(src_ty)) {
            // Vector-typed field — same passthrough.
            src_ref = val_ref(i.args[k]);
          } else if (src_ty.k != SKind::FInt && src_ty.k != SKind::FBits &&
              src_ty.k != SKind::Bool) {
            src_ref = placeholder;
          } else if (field_ty.k != SKind::FInt && field_ty.k != SKind::FBits &&
                     field_ty.k != SKind::Bool) {
            // Source is numeric but the field expects an aggregate.
            src_ref = "undef";
          } else {
            src_ref = widen_for_emit(i.args[k], src_ty, fw);
            if (src_ref == "undef") src_ref = "0";
          }
          uint32_t n = next_llvm_num_++;
          last_n = n;
          out_ += "  %" + std::to_string(n) + " = insertvalue " + ttext +
                  " " + prev + ", " + llvm_type(field_ty) + " " + src_ref +
                  ", " + std::to_string(k) + "\n";
          prev = "%" + std::to_string(n);
        }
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
      case IKind::VecLit: {
        // [e1, e2, ...] -> chain of insertvalue from undef.
        defer_result_realloc(i.result);
        std::string ttext = llvm_type(i.ty);
        SType ety = (i.ty.n_elems > 0 && i.ty.elems)
                        ? i.ty.elems[0]
                        : st(SKind::FInt, 64);
        if (ety.k == SKind::Unit) ety = st(SKind::FInt, 64);
        bool numeric_elem = (ety.k == SKind::FInt || ety.k == SKind::FBits ||
                             ety.k == SKind::Bool);
        uint32_t ew = type_width(ety);
        if (ew == 0) ew = 64;
        std::string prev = "undef";
        uint32_t last_n = 0;
        for (uint32_t k = 0; k < i.args.size(); k++) {
          std::string src_ref;
          if (numeric_elem) {
            SType src_ty = value_ty_for_emit(i.args[k]);
            src_ref = widen_for_emit(i.args[k], src_ty, ew);
            if (src_ref == "undef") src_ref = "0";
          } else {
            // Aggregate element (struct, vector, string). Use the
            // value reference directly — widen_for_emit would
            // replace it with a literal "0" which is invalid for
            // non-numeric types.
            src_ref = val_ref(i.args[k]);
          }
          uint32_t n = next_llvm_num_++;
          last_n = n;
          out_ += "  %" + std::to_string(n) + " = insertvalue " + ttext +
                  " " + prev + ", " + llvm_type(ety) + " " + src_ref +
                  ", " + std::to_string(k) + "\n";
          prev = "%" + std::to_string(n);
        }
        llvm_num_[i.result] = last_n;
        break;
      }
      case IKind::VecAccess: {
        // Lower as: %slot = alloca [N x T]
        //           store [N x T] %vec, ptr %slot
        //           %ep = getelementptr [N x T], ptr %slot, i64 0, i64 %idx
        //           %res = load T, ptr %ep
        defer_result_realloc(i.result);
        SType vec_ty = value_ty_for_emit(i.args[0]);
        SType elem_ty = i.ty;
        if (elem_ty.k == SKind::Unit) elem_ty = st(SKind::FInt, 64);
        // Coerce index to i64.
        SType idx_ty = value_ty_for_emit(i.args[1]);
        std::string idx_ref = widen_for_emit(i.args[1], idx_ty, 64);
        std::string vec_text = llvm_type(vec_ty);
        // alloca
        uint32_t n_slot = next_llvm_num_++;
        out_ += "  %" + std::to_string(n_slot) + " = alloca " + vec_text +
                "\n";
        // store
        out_ += "  store " + vec_text + " " + val_ref(i.args[0]) +
                ", ptr %" + std::to_string(n_slot) + "\n";
        // GEP
        uint32_t n_ep = next_llvm_num_++;
        out_ += "  %" + std::to_string(n_ep) + " = getelementptr " +
                vec_text + ", ptr %" + std::to_string(n_slot) +
                ", i64 0, i64 " + idx_ref + "\n";
        // load
        finalize_deferred_result();
        out_ += "  " + val_ref(i.result) + " = load " + llvm_type(elem_ty) +
                ", ptr %" + std::to_string(n_ep) + "\n";
        break;
      }
      case IKind::VecUpdate: {
        // alloca, store, GEP to element, store new element, load full.
        defer_result_realloc(i.result);
        SType vec_ty = value_ty_for_emit(i.args[0]);
        SType elem_ty = (vec_ty.elems && vec_ty.n_elems > 0)
                            ? vec_ty.elems[0]
                            : st(SKind::FInt, 64);
        if (elem_ty.k == SKind::Unit) elem_ty = st(SKind::FInt, 64);
        SType idx_ty = value_ty_for_emit(i.args[1]);
        std::string idx_ref = widen_for_emit(i.args[1], idx_ty, 64);
        std::string vec_text = llvm_type(vec_ty);
        uint32_t n_slot = next_llvm_num_++;
        out_ += "  %" + std::to_string(n_slot) + " = alloca " + vec_text +
                "\n";
        out_ += "  store " + vec_text + " " + val_ref(i.args[0]) +
                ", ptr %" + std::to_string(n_slot) + "\n";
        uint32_t n_ep = next_llvm_num_++;
        out_ += "  %" + std::to_string(n_ep) + " = getelementptr " +
                vec_text + ", ptr %" + std::to_string(n_slot) +
                ", i64 0, i64 " + idx_ref + "\n";
        // Store the new element. For numeric element types run the
        // value through widen_for_emit so we don't store an i32 into
        // an i64 slot. For aggregate elements (struct, tuple, string),
        // use the value reference directly — widening would replace
        // it with a literal 0 placeholder.
        std::string new_ref;
        if (elem_ty.k == SKind::FInt || elem_ty.k == SKind::FBits ||
            elem_ty.k == SKind::Bool) {
          uint32_t ew = type_width(elem_ty);
          if (ew == 0) ew = 64;
          SType new_src_ty = value_ty_for_emit(i.args[2]);
          new_ref = widen_for_emit(i.args[2], new_src_ty, ew);
        } else {
          new_ref = val_ref(i.args[2]);
        }
        out_ += "  store " + llvm_type(elem_ty) + " " + new_ref +
                ", ptr %" + std::to_string(n_ep) + "\n";
        finalize_deferred_result();
        out_ += "  " + val_ref(i.result) + " = load " + vec_text +
                ", ptr %" + std::to_string(n_slot) + "\n";
        break;
      }
      case IKind::TupleField: {
        auto vt = value_ty_.find(i.args[0]);
        SType src_ty = vt != value_ty_.end() ? vt->second : st(SKind::Unit);
        // If the source isn't a real tuple, just emit a placeholder
        // zero of the field's expected type so the IR stays valid.
        if (src_ty.k != SKind::Tuple) {
          SType ft = i.ty;
          if (ft.k == SKind::Unit) ft = st(SKind::FInt, 64);
          out_ += "  " + val_ref(i.result) + " = add " + llvm_type(ft) +
                  " 0, 0\n";
          break;
        }
        std::string sref = val_ref(i.args[0]);
        if (sref == "undef") {
          // extractvalue from undef is fine but the type must be valid.
        }
        out_ += "  " + val_ref(i.result) + " = extractvalue " +
                llvm_type(src_ty) + " " + sref + ", " +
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
