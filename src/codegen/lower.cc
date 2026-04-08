// LLVM IR builder for Sail SIR.
//
// This is the in-process replacement for the old text-emitting Lowerer.
// We walk the SIR module and call llvm::IRBuilder<> directly so the
// resulting llvm::Module can be partitioned and codegen'd in parallel
// without ever round-tripping through textual .ll files.

#include "codegen/lower.h"

#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Type.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>

#include <cstdio>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sail {

namespace {

// Sail's user-defined `main` function becomes `sail_main` so the C
// runtime's main() can call it. Other names get sanitised so any
// characters LLVM doesn't allow in unquoted identifiers are mapped to
// $XX hex escapes.
std::string mangle_name(std::string_view name) {
  if (name == "main") return "sail_main";
  std::string out;
  out.reserve(name.size());
  for (char c : name) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '$' || c == '.') {
      out += c;
    } else {
      char buf[8];
      std::snprintf(buf, sizeof(buf), "$%02X", (unsigned char)c);
      out += buf;
    }
  }
  if (out.empty() || (out[0] >= '0' && out[0] <= '9')) out = "_" + out;
  return out;
}

class Lowerer {
public:
  Lowerer(const SModule &m, Interner &i)
      : module_(m), interner_(i),
        ctx_(std::make_unique<llvm::LLVMContext>()),
        mod_(std::make_unique<llvm::Module>("sail", *ctx_)) {}

  EmittedModule run() {
    llvm::Triple triple(llvm::sys::getDefaultTargetTriple());
    mod_->setTargetTriple(triple);
    // The driver re-creates a TargetMachine per partition for codegen,
    // but the SIR-to-LLVM lowering itself needs a real DataLayout up
    // front so union storage sizes can be computed via
    // DataLayout::getTypeAllocSize. We initialise the native target
    // (idempotent across calls) and copy its DataLayout onto the
    // module. If target lookup fails for some reason we leave the
    // module's DataLayout empty — union sizing will fall back to a
    // single-byte slot, which is wrong but at least doesn't crash.
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();
    std::string lookup_err;
    if (const llvm::Target *target =
            llvm::TargetRegistry::lookupTarget(triple, lookup_err)) {
      llvm::TargetOptions topts;
      std::unique_ptr<llvm::TargetMachine> tm(target->createTargetMachine(
          triple, /*CPU=*/"generic", /*Features=*/"", topts,
          llvm::Reloc::PIC_, std::nullopt, llvm::CodeGenOptLevel::Default));
      if (tm) mod_->setDataLayout(tm->createDataLayout());
    }

    collect_strings();
    emit_string_globals();
    emit_register_globals();
    declare_externs();
    declare_functions();   // forward-declare every SFunction

    for (const auto &fn : module_.functions) emit_function(fn);

#ifndef NDEBUG
    std::string err;
    llvm::raw_string_ostream os(err);
    if (llvm::verifyModule(*mod_, &os)) {
      std::fprintf(stderr, "sail: verifyModule failed:\n%s\n", err.c_str());
    }
#endif

    EmittedModule out;
    out.ctx = std::move(ctx_);
    out.mod = std::move(mod_);
    return out;
  }

private:
  const SModule &module_;
  Interner &interner_;
  std::unique_ptr<llvm::LLVMContext> ctx_;
  std::unique_ptr<llvm::Module> mod_;

  // String literal pool: symbol id → owning GlobalVariable.
  struct StrEntry {
    llvm::GlobalVariable *gv = nullptr;
    std::string bytes;
  };
  std::unordered_map<uint32_t, StrEntry> str_pool_;
  uint32_t next_str_ = 0;

  // mangled-name → llvm::Function for everything we've created so far
  // (Sail-defined functions, externs, and auto-declared callees).
  std::unordered_map<std::string, llvm::Function *> fn_table_;
  // mangled-name → SType return type for callee return-type recovery
  // (matches the original code's func_return_ty_).
  std::unordered_map<std::string, SType> func_return_ty_;

  // Per-function value map and type map. Cleared at the start of each
  // emit_function() call.
  std::unordered_map<ValueId, llvm::Value *> value_map_;
  std::unordered_map<ValueId, SType> sty_;

  // Helpers ----------------------------------------------------------------

  // Map an SType to an llvm::Type *. Pass `for_value=true` to substitute
  // Unit with i64 (since `void` is only legal as a return type).
  llvm::Type *llvm_type(SType t, bool for_value = false) {
    switch (t.k) {
      case SKind::Unit:
        return for_value ? (llvm::Type *)llvm::Type::getInt64Ty(*ctx_)
                         : llvm::Type::getVoidTy(*ctx_);
      case SKind::Bool:
        return llvm::Type::getInt1Ty(*ctx_);
      case SKind::FInt:
      case SKind::FBits: {
        uint32_t w = t.width ? t.width : 64;
        if (w > 65535) w = 64;
        return llvm::IntegerType::get(*ctx_, w);
      }
      case SKind::Str:
        return llvm::PointerType::get(*ctx_, 0);
      case SKind::Vector: {
        uint32_t n = t.width ? t.width : 1;
        SType e = (t.elems && t.n_elems > 0) ? t.elems[0] : st(SKind::FInt, 64);
        if (e.k == SKind::Unit) e = st(SKind::FInt, 64);
        return llvm::ArrayType::get(llvm_type(e, /*for_value=*/true), n);
      }
      case SKind::Tuple: {
        uint32_t n = t.n_elems;
        if (n > 256) n = 0;
        std::vector<llvm::Type *> fields;
        fields.reserve(n);
        for (uint32_t i = 0; i < n; i++) {
          SType e = t.elems[i];
          if (e.k == SKind::Unit) e = st(SKind::FInt, 64);
          fields.push_back(llvm_type(e, /*for_value=*/true));
        }
        return llvm::StructType::get(*ctx_, fields);
      }
      case SKind::Union:
        return union_storage_type(t.struct_name_id);
      case SKind::List:
        // Lists are an opaque pointer to a runtime cons-cell chain.
        // The element type isn't tracked in LLVM-land — every cell
        // stores an i64 head and the runtime helpers do the work.
        return llvm::PointerType::get(*ctx_, 0);
    }
    return llvm::Type::getVoidTy(*ctx_);
  }

  // Build (or look up) the LLVM struct type used to represent values of
  // a tagged Sail union: `{i64 tag, [N x i8] payload}`. N is the maximum
  // allocation size in bytes across all variants' payload structs, so
  // any variant's payload struct fits in the buffer; UnionMake /
  // UnionGetField bitcast the buffer to the variant's struct type to
  // store / load through it. The result is cached so the SModule's
  // single union name id always maps to the same llvm::StructType.
  //
  // Recursive unions (a variant payload that mentions the union itself)
  // are handled by creating the named StructType up front with an
  // opaque body, inserting it in the cache, and only filling in the
  // body after the recursive variant_payload_type calls have completed.
  // That way `union List = { Nil, Cons : (int, List) }` terminates: the
  // inner reference resolves to the already-cached opaque type, and
  // setBody at the end installs the real `{i64, [N x i8]}` shape. Note
  // that storing a List inside itself by value still produces an
  // ill-defined infinite size — Sail programs that need self-recursive
  // unions must indirect through a list/vector — but the type machinery
  // at least won't loop.
  llvm::StructType *union_storage_type(uint32_t union_name_id) {
    auto it = union_storage_cache_.find(union_name_id);
    if (it != union_storage_cache_.end()) return it->second;
    std::string name = "sail.union." + std::to_string(union_name_id);
    llvm::StructType *st_ty = llvm::StructType::create(*ctx_, name);
    union_storage_cache_[union_name_id] = st_ty;
    auto info_it = module_.union_info.find(union_name_id);
    uint64_t max_bytes = 0;
    if (info_it != module_.union_info.end()) {
      const llvm::DataLayout &dl = mod_->getDataLayout();
      for (const auto &variant : info_it->second) {
        llvm::StructType *vt = variant_payload_type(variant);
        if (!vt || vt->isOpaque()) continue;
        uint64_t sz = dl.getTypeAllocSize(vt).getFixedValue();
        if (sz > max_bytes) max_bytes = sz;
      }
    }
    if (max_bytes == 0) max_bytes = 1;  // empty union: still need a slot
    std::vector<llvm::Type *> fields = {
        llvm::Type::getInt64Ty(*ctx_),
        llvm::ArrayType::get(llvm::Type::getInt8Ty(*ctx_), max_bytes),
    };
    st_ty->setBody(fields);
    return st_ty;
  }

  // LLVM struct type for one variant's payload tuple. Variants with no
  // payload return a literal `{}` (zero-sized struct). Cached per
  // (union name id, variant tag) pair via the storage cache below.
  llvm::StructType *variant_payload_type(const std::vector<SType> &fields) {
    std::vector<llvm::Type *> ll_fields;
    ll_fields.reserve(fields.size());
    for (const SType &f : fields) {
      SType ft = f;
      if (ft.k == SKind::Unit) ft = st(SKind::FInt, 64);
      ll_fields.push_back(llvm_type(ft, /*for_value=*/true));
    }
    return llvm::StructType::get(*ctx_, ll_fields);
  }

  std::unordered_map<uint32_t, llvm::StructType *> union_storage_cache_;

  static uint32_t type_width(SType t) {
    switch (t.k) {
      case SKind::Bool: return 1;
      case SKind::FBits:
      case SKind::FInt: return t.width ? t.width : 64;
      default: return 0;
    }
  }

  static bool is_int_kind(SKind k) {
    return k == SKind::FInt || k == SKind::FBits || k == SKind::Bool;
  }

  // Build a constant-zero/undef placeholder of the given LLVM type.
  llvm::Value *zero_or_undef(llvm::Type *t) {
    return llvm::Constant::getNullValue(t);
  }

  // Look up a Value for the given ValueId. If none was bound (e.g. the
  // SIR builder produced kInvalidValue or skipped over an instruction
  // because of dead code), return a zero of `expected` so the caller can
  // still produce well-formed IR.
  llvm::Value *val_for(ValueId v, llvm::Type *expected) {
    auto it = value_map_.find(v);
    if (it == value_map_.end() || it->second == nullptr) {
      return zero_or_undef(expected);
    }
    return it->second;
  }

  // Coerce v to type want by inserting zext/trunc/bitcast/null as needed.
  // Used at icmp/binop/call sites that need their operands at a specific
  // width.
  llvm::Value *coerce_to(llvm::IRBuilder<> &b, llvm::Value *v,
                         llvm::Type *want) {
    if (v == nullptr) return zero_or_undef(want);
    llvm::Type *have = v->getType();
    if (have == want) return v;
    // Integer ↔ integer width changes.
    if (have->isIntegerTy() && want->isIntegerTy()) {
      unsigned hw = have->getIntegerBitWidth();
      unsigned ww = want->getIntegerBitWidth();
      if (hw == ww) return b.CreateBitCast(v, want);
      if (hw < ww) return b.CreateZExt(v, want);
      return b.CreateTrunc(v, want);
    }
    // Pointer ↔ pointer (opaque): pass through.
    if (have->isPointerTy() && want->isPointerTy()) return v;
    // Pointer → int: ptrtoint.
    if (have->isPointerTy() && want->isIntegerTy()) {
      return b.CreatePtrToInt(v, want);
    }
    // Int → pointer: inttoptr.
    if (have->isIntegerTy() && want->isPointerTy()) {
      return b.CreateIntToPtr(v, want);
    }
    // Aggregate / mismatched: replace with a placeholder.
    return zero_or_undef(want);
  }

  // Setup phase ------------------------------------------------------------

  void collect_strings() {
    for (const auto &fn : module_.functions) {
      for (const auto &i : fn.instrs) {
        if (i.k == IKind::ConstStr && i.str_val.valid()) {
          if (str_pool_.find(i.str_val.id) == str_pool_.end()) {
            StrEntry e;
            e.bytes = std::string(interner_.str(i.str_val));
            str_pool_[i.str_val.id] = std::move(e);
          }
        }
      }
    }
  }

  void emit_string_globals() {
    for (auto &kv : str_pool_) {
      std::string content = kv.second.bytes;
      content.push_back('\0');
      auto *arr_ty = llvm::ArrayType::get(llvm::Type::getInt8Ty(*ctx_),
                                          content.size());
      auto *init = llvm::ConstantDataArray::getString(
          *ctx_, llvm::StringRef(content.data(), content.size()),
          /*AddNull=*/false);
      char buf[32];
      std::snprintf(buf, sizeof(buf), ".str.%u", next_str_++);
      auto *gv = new llvm::GlobalVariable(
          *mod_, arr_ty, /*isConstant=*/true,
          llvm::GlobalValue::PrivateLinkage, init, buf);
      gv->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
      kv.second.gv = gv;
    }
  }

  void emit_register_globals() {
    for (const auto &r : module_.registers) {
      SType rt = r.ty;
      if (rt.k == SKind::Unit) rt = st(SKind::FInt, 64);
      llvm::Type *ty = llvm_type(rt, /*for_value=*/true);
      auto *init = llvm::Constant::getNullValue(ty);
      new llvm::GlobalVariable(
          *mod_, ty, /*isConstant=*/false,
          llvm::GlobalValue::ExternalLinkage, init,
          std::string(interner_.str(r.name)));
    }
  }

  void declare_externs() {
    std::unordered_set<std::string> seen;
    for (const auto &e : module_.externs) {
      std::string en = std::string(interner_.str(e.name));
      if (!seen.insert(en).second) continue;
      std::vector<llvm::Type *> params;
      params.reserve(e.params.size());
      for (const auto &p : e.params) {
        params.push_back(llvm_type(p, /*for_value=*/true));
      }
      llvm::Type *ret_ty = llvm_type(e.ret);
      auto *fty = llvm::FunctionType::get(ret_ty, params, /*isVarArg=*/false);
      auto *fn = llvm::Function::Create(
          fty, llvm::GlobalValue::ExternalLinkage, en, mod_.get());
      fn_table_[en] = fn;
      func_return_ty_[en] = e.ret;
    }
  }

  void declare_functions() {
    for (const auto &fn : module_.functions) {
      std::string name = mangle_name(interner_.str(fn.name));
      if (fn_table_.count(name)) continue;
      std::vector<llvm::Type *> params;
      params.reserve(fn.param_tys.size());
      for (const auto &p : fn.param_tys) {
        params.push_back(llvm_type(p, /*for_value=*/true));
      }
      llvm::Type *ret_ty = llvm_type(fn.return_ty);
      auto *fty = llvm::FunctionType::get(ret_ty, params, /*isVarArg=*/false);
      auto *llvm_fn = llvm::Function::Create(
          fty, llvm::GlobalValue::ExternalLinkage, name, mod_.get());
      fn_table_[name] = llvm_fn;
      func_return_ty_[name] = fn.return_ty;
    }
  }

  // Lazily declare a callee whose signature isn't otherwise known
  // (e.g. a `val` declaration in the Sail source that didn't make it
  // into module_.externs). The signature is inferred from the SIR Call
  // instruction itself: the return type comes from i.ty, and the
  // argument types come from sty_ (whose entries were populated as we
  // walked earlier instructions in the same function). This is good
  // enough because Sail's type inference already pinned the call site
  // to a concrete type even when the declaration is opaque to codegen.
  llvm::Function *lazy_declare_callee(const std::string &callee,
                                      const SInstr &call) {
    auto it = fn_table_.find(callee);
    if (it != fn_table_.end()) return it->second;
    std::vector<llvm::Type *> params;
    params.reserve(call.args.size());
    for (ValueId a : call.args) {
      SType at = sty_for(a);
      if (at.k == SKind::Unit) at = st(SKind::FInt, 64);
      params.push_back(llvm_type(at, /*for_value=*/true));
    }
    SType rt = call.ty;
    llvm::Type *ret_ty = llvm_type(rt);
    auto *fty = llvm::FunctionType::get(ret_ty, params, /*isVarArg=*/false);
    auto *fn = llvm::Function::Create(
        fty, llvm::GlobalValue::ExternalLinkage, callee, mod_.get());
    fn_table_[callee] = fn;
    if (rt.k != SKind::Unit) func_return_ty_[callee] = rt;
    return fn;
  }

  // Function emission ------------------------------------------------------

  void emit_function(const SFunction &fn) {
    std::string name = mangle_name(interner_.str(fn.name));
    llvm::Function *F = fn_table_[name];
    if (!F) return;
    if (!F->empty()) return;  // already emitted (e.g. duplicate name)

    value_map_.clear();
    sty_.clear();

    auto *entry = llvm::BasicBlock::Create(*ctx_, "entry", F);
    llvm::IRBuilder<> b(entry);

    // Bind parameters: SIR uses ValueId 0..N-1 for the function's params.
    {
      unsigned i = 0;
      for (auto &arg : F->args()) {
        ValueId vid = ValueId(i);
        // Coerce to the SIR-declared type if it differs (Unit→i64).
        SType pty = (i < fn.param_tys.size()) ? fn.param_tys[i]
                                              : st(SKind::FInt, 64);
        if (pty.k == SKind::Unit) pty = st(SKind::FInt, 64);
        value_map_[vid] = &arg;
        sty_[vid] = pty;
        i++;
      }
    }

    // Hoist entry-block allocas.
    for (const auto &a : fn.entry_allocas) {
      SType aty = a.ty;
      if (aty.k == SKind::Unit) aty = st(SKind::FInt, 64);
      llvm::Value *v = b.CreateAlloca(llvm_type(aty, /*for_value=*/true));
      value_map_[a.result] = v;
      sty_[a.result] = aty;
    }

    // Pre-create LLVM blocks for every Label so forward branches resolve.
    std::unordered_map<int64_t, llvm::BasicBlock *> blocks;
    for (const auto &ins : fn.instrs) {
      if (ins.k == IKind::Label && !blocks.count(ins.int_val)) {
        blocks[ins.int_val] = llvm::BasicBlock::Create(
            *ctx_, "bb" + std::to_string(ins.int_val), F);
      }
    }

    bool block_terminated = false;
    for (const auto &ins : fn.instrs) {
      if (ins.k == IKind::Label) {
        llvm::BasicBlock *target = blocks[ins.int_val];
        if (!block_terminated && b.GetInsertBlock()->getTerminator() == nullptr) {
          b.CreateBr(target);
        }
        b.SetInsertPoint(target);
        block_terminated = false;
        continue;
      }
      if (block_terminated) {
        if (ins.result != kInvalidValue) sty_[ins.result] = ins.ty;
        continue;
      }
      if (ins.result != kInvalidValue) sty_[ins.result] = ins.ty;
      emit_instr(b, fn, ins, blocks);
      if (ins.k == IKind::Ret || ins.k == IKind::Br ||
          ins.k == IKind::CondBr) {
        block_terminated = true;
      }
    }

    if (!block_terminated && b.GetInsertBlock()->getTerminator() == nullptr) {
      // Synthetic return so the IR is well-formed.
      if (fn.return_ty.k == SKind::Unit) {
        b.CreateRetVoid();
      } else {
        llvm::Type *rt = llvm_type(fn.return_ty);
        b.CreateRet(llvm::Constant::getNullValue(rt));
      }
    }
  }

  // Lookup an SType for a ValueId, falling back to FInt(64).
  SType sty_for(ValueId v) {
    auto it = sty_.find(v);
    if (it != sty_.end()) return it->second;
    return st(SKind::FInt, 64);
  }

  void emit_instr(llvm::IRBuilder<> &b, const SFunction &fn,
                  const SInstr &i,
                  std::unordered_map<int64_t, llvm::BasicBlock *> &blocks) {
    (void)fn;
    switch (i.k) {
      case IKind::ConstInt: {
        llvm::Type *ty = llvm_type(i.ty.k == SKind::Unit
                                       ? st(SKind::FInt, 64)
                                       : i.ty,
                                   /*for_value=*/true);
        unsigned w = ty->isIntegerTy() ? ty->getIntegerBitWidth() : 64;
        value_map_[i.result] = llvm::ConstantInt::get(
            llvm::IntegerType::get(*ctx_, w), (uint64_t)i.int_val,
            /*IsSigned=*/true);
        break;
      }
      case IKind::ConstBool: {
        value_map_[i.result] = llvm::ConstantInt::get(
            llvm::Type::getInt1Ty(*ctx_), i.bool_val ? 1 : 0);
        break;
      }
      case IKind::ConstUnit:
        // Unit has no value-side representation. Anything that looks
        // it up will get a zero-of-expected-type via val_for().
        break;
      case IKind::ConstStr: {
        auto it = str_pool_.find(i.str_val.id);
        if (it == str_pool_.end()) {
          value_map_[i.result] = llvm::ConstantPointerNull::get(
              llvm::PointerType::get(*ctx_, 0));
          break;
        }
        // Pointer to first byte of the global; in opaque-ptr LLVM the
        // global itself already has type ptr.
        value_map_[i.result] = it->second.gv;
        break;
      }
      case IKind::Add: case IKind::Sub: case IKind::Mul:
      case IKind::SDiv: case IKind::SRem: case IKind::Shl:
      case IKind::LShr: case IKind::AShr: case IKind::And:
      case IKind::Or: case IKind::Xor: {
        uint32_t w = type_width(i.ty);
        if (w == 0) w = 64;
        llvm::Type *ity = llvm::IntegerType::get(*ctx_, w);
        llvm::Value *a = coerce_to(b, val_for(i.args[0], ity), ity);
        llvm::Value *c = coerce_to(b, val_for(i.args[1], ity), ity);
        llvm::Value *r = nullptr;
        switch (i.k) {
          case IKind::Add:  r = b.CreateAdd(a, c); break;
          case IKind::Sub:  r = b.CreateSub(a, c); break;
          case IKind::Mul:  r = b.CreateMul(a, c); break;
          case IKind::SDiv: r = b.CreateSDiv(a, c); break;
          case IKind::SRem: r = b.CreateSRem(a, c); break;
          case IKind::Shl:  r = b.CreateShl(a, c); break;
          case IKind::LShr: r = b.CreateLShr(a, c); break;
          case IKind::AShr: r = b.CreateAShr(a, c); break;
          case IKind::And:  r = b.CreateAnd(a, c); break;
          case IKind::Or:   r = b.CreateOr(a, c); break;
          case IKind::Xor:  r = b.CreateXor(a, c); break;
          default: break;
        }
        value_map_[i.result] = r;
        break;
      }
      case IKind::ICmpEq: case IKind::ICmpNe:
      case IKind::ICmpSLt: case IKind::ICmpSLe:
      case IKind::ICmpSGt: case IKind::ICmpSGe:
      case IKind::ICmpULt: case IKind::ICmpULe:
      case IKind::ICmpUGt: case IKind::ICmpUGe: {
        SType ta = sty_for(i.args[0]);
        SType tb = sty_for(i.args[1]);
        uint32_t wa = type_width(ta);
        uint32_t wb = type_width(tb);
        uint32_t w = wa > wb ? wa : wb;
        if (w == 0) w = 64;
        llvm::Type *ity = llvm::IntegerType::get(*ctx_, w);
        llvm::Value *a = coerce_to(b, val_for(i.args[0], ity), ity);
        llvm::Value *c = coerce_to(b, val_for(i.args[1], ity), ity);
        llvm::Value *r = nullptr;
        switch (i.k) {
          case IKind::ICmpEq:  r = b.CreateICmpEQ(a, c); break;
          case IKind::ICmpNe:  r = b.CreateICmpNE(a, c); break;
          case IKind::ICmpSLt: r = b.CreateICmpSLT(a, c); break;
          case IKind::ICmpSLe: r = b.CreateICmpSLE(a, c); break;
          case IKind::ICmpSGt: r = b.CreateICmpSGT(a, c); break;
          case IKind::ICmpSGe: r = b.CreateICmpSGE(a, c); break;
          case IKind::ICmpULt: r = b.CreateICmpULT(a, c); break;
          case IKind::ICmpULe: r = b.CreateICmpULE(a, c); break;
          case IKind::ICmpUGt: r = b.CreateICmpUGT(a, c); break;
          case IKind::ICmpUGe: r = b.CreateICmpUGE(a, c); break;
          default: break;
        }
        value_map_[i.result] = r;
        break;
      }
      case IKind::Neg: {
        SType ty = sty_for(i.args[0]);
        if (ty.k == SKind::Unit) ty = st(SKind::FInt, 64);
        llvm::Type *ity = llvm_type(ty, /*for_value=*/true);
        llvm::Value *a = coerce_to(b, val_for(i.args[0], ity), ity);
        value_map_[i.result] = b.CreateNeg(a);
        break;
      }
      case IKind::Not: {
        SType ty = sty_for(i.args[0]);
        if (ty.k == SKind::Unit) ty = st(SKind::Bool);
        llvm::Type *ity = llvm_type(ty, /*for_value=*/true);
        llvm::Value *a = coerce_to(b, val_for(i.args[0], ity), ity);
        value_map_[i.result] = b.CreateNot(a);
        break;
      }
      case IKind::Call: {
        std::string callee = mangle_name(interner_.str(i.callee));
        llvm::Function *callee_fn = lazy_declare_callee(callee, i);
        llvm::FunctionType *fty = callee_fn->getFunctionType();

        std::vector<llvm::Value *> args;
        args.reserve(i.args.size());
        for (size_t k = 0; k < i.args.size(); k++) {
          llvm::Type *want;
          if (!fty->isVarArg() && k < fty->getNumParams()) {
            want = fty->getParamType(k);
          } else {
            // Varargs slot or unknown — pick the value's apparent type
            // from sty_, then promote i1→i32 to mimic C calling.
            SType at = sty_for(i.args[k]);
            if (at.k == SKind::Unit) at = st(SKind::FInt, 64);
            want = llvm_type(at, /*for_value=*/true);
            if (want->isIntegerTy(1)) {
              want = llvm::Type::getInt32Ty(*ctx_);
            }
          }
          llvm::Value *v = val_for(i.args[k], want);
          args.push_back(coerce_to(b, v, want));
        }
        llvm::Value *r = b.CreateCall(callee_fn, args);
        if (!fty->getReturnType()->isVoidTy()) {
          value_map_[i.result] = r;
          // Update sty_ to whatever we know the function actually returns.
          auto frt = func_return_ty_.find(callee);
          if (frt != func_return_ty_.end()) sty_[i.result] = frt->second;
        }
        break;
      }
      case IKind::Ret: {
        if (i.args.empty() || fn.return_ty.k == SKind::Unit) {
          if (fn.return_ty.k == SKind::Unit) {
            b.CreateRetVoid();
          } else {
            b.CreateRet(llvm::Constant::getNullValue(llvm_type(fn.return_ty)));
          }
          break;
        }
        llvm::Type *rt = llvm_type(fn.return_ty);
        llvm::Value *v = val_for(i.args[0], rt);
        // For aggregate returns, only emit if the types match exactly;
        // otherwise return undef. This mirrors the original text emitter.
        if (rt->isStructTy() || rt->isArrayTy()) {
          if (v->getType() == rt) {
            b.CreateRet(v);
          } else {
            b.CreateRet(llvm::UndefValue::get(rt));
          }
        } else if (rt->isPointerTy()) {
          if (v->getType()->isPointerTy()) {
            b.CreateRet(v);
          } else {
            b.CreateRet(llvm::ConstantPointerNull::get(
                llvm::cast<llvm::PointerType>(rt)));
          }
        } else {
          b.CreateRet(coerce_to(b, v, rt));
        }
        break;
      }
      case IKind::ZExt:
      case IKind::SExt:
      case IKind::Trunc: {
        SType src_ty = sty_for(i.args[0]);
        if (src_ty.k == SKind::Unit) src_ty = st(SKind::FInt, 64);
        SType dst_ty = i.ty;
        if (dst_ty.k == SKind::Unit) dst_ty = st(SKind::FInt, 64);
        uint32_t sw = type_width(src_ty);
        uint32_t dw = type_width(dst_ty);
        llvm::Type *dt = llvm_type(dst_ty, /*for_value=*/true);
        if (sw == 0 || dw == 0) {
          value_map_[i.result] = llvm::Constant::getNullValue(dt);
          break;
        }
        llvm::Type *srct = llvm_type(src_ty, /*for_value=*/true);
        llvm::Value *v = val_for(i.args[0], srct);
        v = coerce_to(b, v, srct);
        if (sw == dw) {
          value_map_[i.result] = v;
        } else if (sw < dw) {
          if (i.k == IKind::SExt) {
            value_map_[i.result] = b.CreateSExt(v, dt);
          } else {
            value_map_[i.result] = b.CreateZExt(v, dt);
          }
        } else {
          value_map_[i.result] = b.CreateTrunc(v, dt);
        }
        break;
      }
      case IKind::Alloca:
        // Already hoisted in emit_function().
        break;
      case IKind::Store: {
        // args[0] = ptr, args[1] = val.
        SType vty = sty_for(i.args[1]);
        if (vty.k == SKind::Unit) vty = i.ty;
        if (vty.k == SKind::Unit) vty = st(SKind::FInt, 64);
        llvm::Type *vt = llvm_type(vty, /*for_value=*/true);
        llvm::Value *val = val_for(i.args[1], vt);
        if (is_int_kind(vty.k)) val = coerce_to(b, val, vt);
        llvm::Value *ptr = val_for(i.args[0], llvm::PointerType::get(*ctx_, 0));
        b.CreateStore(val, ptr);
        break;
      }
      case IKind::Load: {
        SType lty = i.ty;
        if (lty.k == SKind::Unit) lty = st(SKind::FInt, 64);
        sty_[i.result] = lty;
        llvm::Type *lt = llvm_type(lty, /*for_value=*/true);
        llvm::Value *ptr = val_for(i.args[0], llvm::PointerType::get(*ctx_, 0));
        value_map_[i.result] = b.CreateLoad(lt, ptr);
        break;
      }
      case IKind::Br: {
        auto it = blocks.find(i.int_val);
        if (it != blocks.end()) b.CreateBr(it->second);
        break;
      }
      case IKind::CondBr: {
        auto t = blocks.find(i.int_val);
        auto f = blocks.find(i.int_val2);
        if (t == blocks.end() || f == blocks.end()) break;
        llvm::Value *cond = val_for(i.args[0], llvm::Type::getInt1Ty(*ctx_));
        cond = coerce_to(b, cond, llvm::Type::getInt1Ty(*ctx_));
        b.CreateCondBr(cond, t->second, f->second);
        break;
      }
      case IKind::Label:
        // Handled in emit_function().
        break;
      case IKind::MakeTuple: {
        llvm::Type *tty = llvm_type(i.ty);
        if (!tty->isStructTy()) {
          value_map_[i.result] = llvm::UndefValue::get(tty);
          break;
        }
        auto *st_ty = llvm::cast<llvm::StructType>(tty);
        llvm::Value *agg = llvm::UndefValue::get(st_ty);
        for (uint32_t k = 0; k < i.args.size(); k++) {
          if (k >= st_ty->getNumElements()) break;
          llvm::Type *ft = st_ty->getElementType(k);
          llvm::Value *v = val_for(i.args[k], ft);
          if (ft->isIntegerTy()) {
            v = coerce_to(b, v, ft);
          } else if (v->getType() != ft) {
            v = llvm::Constant::getNullValue(ft);
          }
          agg = b.CreateInsertValue(agg, v, k);
        }
        value_map_[i.result] = agg;
        break;
      }
      case IKind::TupleField: {
        SType src_ty = sty_for(i.args[0]);
        if (src_ty.k != SKind::Tuple) {
          llvm::Type *ft = llvm_type(i.ty.k == SKind::Unit
                                         ? st(SKind::FInt, 64)
                                         : i.ty,
                                     /*for_value=*/true);
          value_map_[i.result] = llvm::Constant::getNullValue(ft);
          break;
        }
        llvm::Type *st_ty = llvm_type(src_ty);
        llvm::Value *src = val_for(i.args[0], st_ty);
        if (src->getType() != st_ty) src = llvm::UndefValue::get(st_ty);
        value_map_[i.result] = b.CreateExtractValue(src, (unsigned)i.int_val);
        break;
      }
      case IKind::RegLoad: {
        std::string rname = std::string(interner_.str(i.str_val));
        auto *gv = mod_->getNamedGlobal(rname);
        if (!gv) {
          // Should have been emitted already, but be defensive.
          llvm::Type *t = llvm_type(i.ty.k == SKind::Unit
                                        ? st(SKind::FInt, 64)
                                        : i.ty,
                                    /*for_value=*/true);
          gv = new llvm::GlobalVariable(
              *mod_, t, false, llvm::GlobalValue::ExternalLinkage,
              llvm::Constant::getNullValue(t), rname);
        }
        llvm::Type *lt = llvm_type(i.ty.k == SKind::Unit
                                       ? st(SKind::FInt, 64)
                                       : i.ty,
                                   /*for_value=*/true);
        value_map_[i.result] = b.CreateLoad(lt, gv);
        break;
      }
      case IKind::RegStore: {
        std::string rname = std::string(interner_.str(i.str_val));
        auto *gv = mod_->getNamedGlobal(rname);
        if (!gv) break;
        llvm::Type *vt = gv->getValueType();
        llvm::Value *val = val_for(i.args[0], vt);
        if (vt->isIntegerTy()) val = coerce_to(b, val, vt);
        b.CreateStore(val, gv);
        break;
      }
      case IKind::VecLit: {
        llvm::Type *vec_ty_llvm = llvm_type(i.ty);
        if (!vec_ty_llvm->isArrayTy()) {
          value_map_[i.result] = llvm::UndefValue::get(vec_ty_llvm);
          break;
        }
        auto *arr_ty = llvm::cast<llvm::ArrayType>(vec_ty_llvm);
        llvm::Type *et = arr_ty->getElementType();
        llvm::Value *agg = llvm::UndefValue::get(arr_ty);
        for (uint32_t k = 0; k < i.args.size(); k++) {
          if (k >= arr_ty->getNumElements()) break;
          llvm::Value *v = val_for(i.args[k], et);
          if (et->isIntegerTy()) {
            v = coerce_to(b, v, et);
          } else if (v->getType() != et) {
            // Aggregate element with a type mismatch — substitute a
            // null of the expected type so insertvalue stays well-typed.
            v = llvm::Constant::getNullValue(et);
          }
          agg = b.CreateInsertValue(agg, v, k);
        }
        value_map_[i.result] = agg;
        break;
      }
      case IKind::VecAccess: {
        SType vec_ty = sty_for(i.args[0]);
        SType elem_ty = i.ty;
        if (elem_ty.k == SKind::Unit) elem_ty = st(SKind::FInt, 64);
        llvm::Type *vec_llvm = llvm_type(vec_ty);
        llvm::Type *elem_llvm = llvm_type(elem_ty, /*for_value=*/true);
        llvm::Type *i64 = llvm::Type::getInt64Ty(*ctx_);
        llvm::Value *vec_val = val_for(i.args[0], vec_llvm);
        if (vec_val->getType() != vec_llvm) {
          vec_val = llvm::UndefValue::get(vec_llvm);
        }
        llvm::Value *idx = coerce_to(b, val_for(i.args[1], i64), i64);
        llvm::Value *slot = b.CreateAlloca(vec_llvm);
        b.CreateStore(vec_val, slot);
        llvm::Value *zero = llvm::ConstantInt::get(i64, 0);
        llvm::Value *gep = b.CreateGEP(vec_llvm, slot, {zero, idx});
        value_map_[i.result] = b.CreateLoad(elem_llvm, gep);
        break;
      }
      case IKind::VecUpdate: {
        SType vec_ty = sty_for(i.args[0]);
        SType elem_ty = (vec_ty.elems && vec_ty.n_elems > 0)
                            ? vec_ty.elems[0]
                            : st(SKind::FInt, 64);
        if (elem_ty.k == SKind::Unit) elem_ty = st(SKind::FInt, 64);
        llvm::Type *vec_llvm = llvm_type(vec_ty);
        llvm::Type *elem_llvm = llvm_type(elem_ty, /*for_value=*/true);
        llvm::Type *i64 = llvm::Type::getInt64Ty(*ctx_);
        llvm::Value *vec_val = val_for(i.args[0], vec_llvm);
        if (vec_val->getType() != vec_llvm) {
          vec_val = llvm::UndefValue::get(vec_llvm);
        }
        llvm::Value *idx = coerce_to(b, val_for(i.args[1], i64), i64);
        llvm::Value *slot = b.CreateAlloca(vec_llvm);
        b.CreateStore(vec_val, slot);
        llvm::Value *zero = llvm::ConstantInt::get(i64, 0);
        llvm::Value *gep = b.CreateGEP(vec_llvm, slot, {zero, idx});
        llvm::Value *new_val = val_for(i.args[2], elem_llvm);
        if (elem_llvm->isIntegerTy()) {
          new_val = coerce_to(b, new_val, elem_llvm);
        } else if (new_val->getType() != elem_llvm) {
          new_val = llvm::Constant::getNullValue(elem_llvm);
        }
        b.CreateStore(new_val, gep);
        value_map_[i.result] = b.CreateLoad(vec_llvm, slot);
        break;
      }
      case IKind::Phi:
        // Phase 1 didn't emit phis from the text emitter; skip.
        break;
      case IKind::UnionMake: {
        // Build a value of `{i64 tag, [N x i8]}` for the requested
        // variant. The payload is constructed as the variant's own
        // struct type, then stored through a pointer bitcast onto the
        // union's payload buffer so the bytes are laid out exactly
        // where the matching UnionGetField will read them.
        SType union_ty = i.ty;
        llvm::StructType *storage =
            union_storage_type(union_ty.struct_name_id);
        llvm::Value *slot = b.CreateAlloca(storage);
        llvm::Type *i64 = llvm::Type::getInt64Ty(*ctx_);
        // Store the tag at field 0.
        llvm::Value *tag_ptr = b.CreateStructGEP(storage, slot, 0);
        b.CreateStore(llvm::ConstantInt::get(i64, (uint64_t)i.int_val), tag_ptr);
        // Build the variant's payload struct value (or skip if it's a
        // nullary variant).
        const std::vector<SType> *variant_fields = nullptr;
        auto info_it = module_.union_info.find(union_ty.struct_name_id);
        if (info_it != module_.union_info.end() &&
            size_t(i.int_val) < info_it->second.size()) {
          variant_fields = &info_it->second[size_t(i.int_val)];
        }
        if (variant_fields && !variant_fields->empty()) {
          llvm::StructType *vt = variant_payload_type(*variant_fields);
          llvm::Value *agg = llvm::UndefValue::get(vt);
          for (uint32_t k = 0; k < i.args.size() && k < vt->getNumElements();
               k++) {
            llvm::Type *ft = vt->getElementType(k);
            llvm::Value *v = val_for(i.args[k], ft);
            if (ft->isIntegerTy()) {
              v = coerce_to(b, v, ft);
            } else if (v->getType() != ft) {
              // Aggregate field type mismatch: fall back to a null of
              // the field type so insertvalue stays well-typed. Real
              // mismatches here indicate a sir_build/codegen disagreement
              // about variant layout and would surface as test failures.
              v = llvm::Constant::getNullValue(ft);
            }
            agg = b.CreateInsertValue(agg, v, k);
          }
          // Bitcast the payload buffer pointer (the [N x i8] array
          // field) to a pointer-to-variant-struct and store. With
          // opaque pointers the bitcast is a no-op at the IR level —
          // we just need a pointer to that field.
          llvm::Value *payload_ptr = b.CreateStructGEP(storage, slot, 1);
          b.CreateStore(agg, payload_ptr);
        }
        // Load the freshly-built union back as a value so downstream
        // ops see an SSA value instead of the alloca pointer.
        value_map_[i.result] = b.CreateLoad(storage, slot);
        break;
      }
      case IKind::UnionTag: {
        SType union_ty = sty_for(i.args[0]);
        llvm::StructType *storage =
            union_storage_type(union_ty.struct_name_id);
        llvm::Value *uv = val_for(i.args[0], storage);
        if (uv->getType() != storage) uv = llvm::UndefValue::get(storage);
        value_map_[i.result] = b.CreateExtractValue(uv, 0);
        break;
      }
      case IKind::UnionGetField: {
        SType union_ty = sty_for(i.args[0]);
        llvm::StructType *storage =
            union_storage_type(union_ty.struct_name_id);
        llvm::Value *uv = val_for(i.args[0], storage);
        if (uv->getType() != storage) uv = llvm::UndefValue::get(storage);
        // Materialise the union value into stack memory so we can take
        // a pointer to its payload buffer and reload through the
        // variant's struct type.
        llvm::Value *slot = b.CreateAlloca(storage);
        b.CreateStore(uv, slot);
        const std::vector<SType> *variant_fields = nullptr;
        auto info_it = module_.union_info.find(union_ty.struct_name_id);
        if (info_it != module_.union_info.end() &&
            size_t(i.int_val) < info_it->second.size()) {
          variant_fields = &info_it->second[size_t(i.int_val)];
        }
        llvm::Type *result_ty = llvm_type(i.ty.k == SKind::Unit
                                              ? st(SKind::FInt, 64)
                                              : i.ty,
                                          /*for_value=*/true);
        if (!variant_fields ||
            size_t(i.int_val2) >= variant_fields->size()) {
          value_map_[i.result] = llvm::Constant::getNullValue(result_ty);
          break;
        }
        llvm::StructType *vt = variant_payload_type(*variant_fields);
        llvm::Value *payload_ptr = b.CreateStructGEP(storage, slot, 1);
        // Load the entire variant payload struct, then extract the
        // requested field. We could GEP into a single element instead,
        // but loading the whole struct is simpler and lets mem2reg
        // collapse the alloca later. With opaque pointers the bitcast
        // from the i8-array-field pointer to a variant-struct pointer
        // is a no-op.
        llvm::Value *full = b.CreateLoad(vt, payload_ptr);
        value_map_[i.result] =
            b.CreateExtractValue(full, (unsigned)i.int_val2);
        break;
      }
    }
  }
};

}  // namespace

EmittedModule emit_llvm(const SModule &module, Interner &interner) {
  Lowerer l(module, interner);
  return l.run();
}

}  // namespace sail
