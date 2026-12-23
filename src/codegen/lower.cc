// LLVM IR builder for Sail SIR.
//
// This is the in-process replacement for the old text-emitting Lowerer.
// We walk the SIR module and call llvm::IRBuilder<> directly so the
// resulting llvm::Module can be partitioned and codegen'd in parallel
// without ever round-tripping through textual .ll files.

#include "codegen/lower.h"

#include "codegen/mangle.h"

#include <llvm/BinaryFormat/Dwarf.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DIBuilder.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DebugInfoMetadata.h>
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

#include <algorithm>
#include <format>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sail {

namespace {

using sail::zencode;

class Lowerer {
public:
  Lowerer(SModule &m, Interner &i, const SourceManager &sm,
          CppAbiMetadata *cpp_abi)
      : module_(m), interner_(i), sm_(sm), cpp_abi_(cpp_abi),
        ctx_(std::make_unique<llvm::LLVMContext>()),
        mod_(std::make_unique<llvm::Module>("sail", *ctx_)) {}

  EmittedModule run(bool emit_cpp) {
    llvm::Triple triple(llvm::sys::getDefaultTargetTriple());
    mod_->setTargetTriple(triple);
    // Debug info module flags must be set before any DIBuilder calls.
    // Use the standard "Debug Info Version" + "Dwarf Version" pair so
    // the LLVM verifier and the AsmPrinter both recognise the metadata.
    mod_->addModuleFlag(llvm::Module::Warning, "Debug Info Version",
                        llvm::DEBUG_METADATA_VERSION);
    mod_->addModuleFlag(llvm::Module::Max, "Dwarf Version", 4);
    // DIBuilder + a single DICompileUnit. The compile unit references
    // the first source file as its "main" file; per-instruction
    // DILocations point at their own DIFile via the file_for() cache,
    // so multi-file projects still attribute lines to the right source.
    dib_ = std::make_unique<llvm::DIBuilder>(*mod_);
    {
      llvm::DIFile *cu_file = file_for(1);
      if (!cu_file) {
        // No source files registered (in-memory mode, etc.). Build a
        // synthetic <unknown> file so the compile unit is well-formed.
        cu_file = dib_->createFile("<unknown>", ".");
      }
      cu_ = dib_->createCompileUnit(llvm::dwarf::DW_LANG_C, cu_file, "sailc",
                                    /*isOptimized=*/true, /*Flags=*/"",
                                    /*RV=*/0);
    }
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
          triple, /*CPU=*/"generic", /*Features=*/"", topts, llvm::Reloc::PIC_,
          std::nullopt, llvm::CodeGenOptLevel::Default));
      if (tm)
        mod_->setDataLayout(tm->createDataLayout());
    }

    collect_strings();
    emit_string_globals();
    build_state_type();
    declare_externs();
    declare_functions(); // forward-declare every SFunction

    for (const auto &fn : module_.functions)
      emit_function(fn);
    emit_public_aliases();
    if (emit_cpp)
      for (const auto &fn : module_.functions)
        emit_bit_bridge(fn);

    // DIBuilder must finalize before verifyModule so all temporary
    // metadata nodes get resolved into their final form. Skipping this
    // surfaces as malformed-metadata errors at verify time.
    dib_->finalize();

#ifndef NDEBUG
    std::string err;
    llvm::raw_string_ostream os(err);
    if (llvm::verifyModule(*mod_, &os)) {
      llvm::errs() << "sail: verifyModule failed:\n" << err << "\n";
    }
#endif

    EmittedModule out;
    out.ctx = std::move(ctx_);
    out.mod = std::move(mod_);
    return out;
  }

private:
  SModule &module_;
  Interner &interner_;
  const SourceManager &sm_;
  CppAbiMetadata *cpp_abi_;
  std::unique_ptr<llvm::LLVMContext> ctx_;
  std::unique_ptr<llvm::Module> mod_;
  // DWARF debug-info state. dib_ is constructed at the top of run().
  // cu_ is the single DICompileUnit; per-file DIFiles are cached in
  // file_cache_ on first use, so multi-file projects produce one
  // DIFile per source.
  std::unique_ptr<llvm::DIBuilder> dib_;
  llvm::DICompileUnit *cu_ = nullptr;
  std::unordered_map<u32, llvm::DIFile *> file_cache_;
  // Placeholder DIBasicType used by DISubroutineType. We don't track
  // real Sail types in DWARF yet (Step 5 of the debug-info plan), so
  // every parameter / return slot points at this single i64.
  llvm::DIBasicType *placeholder_ty_ = nullptr;
  // The DISubprogram for the function currently being emitted, so the
  // per-instruction set_builder_loc helper can scope DILocations to it
  // in Step 4. Reset on every emit_function entry.
  llvm::DISubprogram *cur_sp_ = nullptr;

  // Set the IRBuilder's current debug location from a SourceLoc. Any
  // llvm::Instruction the builder creates after this call inherits the
  // resulting !dbg, including helper-emitted instructions inside
  // coerce / cast / bitfield splice (which is the whole reason we use
  // SetCurrentDebugLocation rather than per-result setDebugLoc).
  // Clears the loc when the source loc is invalid or there's no
  // active subprogram, so synthetic instructions don't accidentally
  // inherit a stale location from the previous SInstr.
  void set_builder_loc(llvm::IRBuilder<> &b, SourceLoc loc) {
    if (!cur_sp_ || !loc.valid() || loc.file() == 0 ||
        loc.file() > sm_.file_count()) {
      b.SetCurrentDebugLocation(llvm::DebugLoc());
      return;
    }
    u32 line = 0, col = 0;
    sm_.loc_to_line_col(loc, &line, &col);
    b.SetCurrentDebugLocation(llvm::DILocation::get(*ctx_, line, col, cur_sp_));
  }

  // Cached i64 placeholder DIBasicType. Real per-parameter / per-local
  // DWARF type descriptors are Step 5; until then every type slot in a
  // DISubroutineType points at this one node.
  llvm::DIBasicType *placeholder_di_type() {
    if (!placeholder_ty_)
      placeholder_ty_ =
          dib_->createBasicType("i64", 64, llvm::dwarf::DW_ATE_signed);
    return placeholder_ty_;
  }

  // Build a DISubprogram for the LLVM function `F` whose source comes
  // from `fn`. The subprogram is attached to F via setSubprogram and
  // returned so the caller can stash it on cur_sp_ for use by the
  // per-instruction loc plumbing in Step 4.
  llvm::DISubprogram *make_subprogram(llvm::Function *F, const SFunction &fn) {
    // Pick the first instruction with a valid loc as the function's
    // declaration line. Fall back to entry allocas, then to (1, 1) of
    // the compile unit's file.
    auto first_loc = [](const std::vector<SInstr> &v) -> SourceLoc {
      for (const auto &i : v)
        if (i.loc.valid())
          return i.loc;
      return {};
    };
    SourceLoc decl_loc = first_loc(fn.entry_allocas);
    if (!decl_loc.valid())
      decl_loc = first_loc(fn.instrs);
    llvm::DIFile *file = nullptr;
    u32 line = 1;
    if (decl_loc.valid()) {
      file = file_for(decl_loc.file());
      u32 col = 0;
      sm_.loc_to_line_col(decl_loc, &line, &col);
    }
    if (!file) {
      // Fall back to the compile unit's anchor file. cu_->getFile()
      // is always non-null because we built one synthetic <unknown>
      // file for the no-source case in run().
      file = cu_->getFile();
    }
    // DISubroutineType placeholder: one i64 element. The first slot
    // is the return type, the rest would be parameters — we keep it
    // minimal until Step 5 wires real type descriptors.
    llvm::Metadata *type_array[] = {placeholder_di_type()};
    llvm::DISubroutineType *sty =
        dib_->createSubroutineType(dib_->getOrCreateTypeArray(type_array));
    // The unmangled Sail name isn't recoverable from SFunction post-
    // specialization (multiple specs share the same source name but
    // have distinct mangled names). Use the mangled name as both
    // until a parallel-stable mapping exists.
    llvm::StringRef name = F->getName();
    llvm::DISubprogram::DISPFlags spflags =
        llvm::DISubprogram::SPFlagDefinition;
    if (F->hasInternalLinkage())
      spflags |= llvm::DISubprogram::SPFlagLocalToUnit;
    llvm::DISubprogram *sp =
        dib_->createFunction(cu_, name, name, file, line, sty, line,
                             llvm::DINode::FlagPrototyped, spflags);
    F->setSubprogram(sp);
    return sp;
  }

  // Look up (or build) a DIFile for the given SourceManager file id.
  // Returns nullptr when the id is invalid or refers to an unloaded
  // file — callers fall back to the compile unit's file or skip
  // attaching debug info.
  llvm::DIFile *file_for(u32 file_id) {
    if (file_id == 0 || file_id > sm_.file_count())
      return nullptr;
    auto it = file_cache_.find(file_id);
    if (it != file_cache_.end())
      return it->second;
    const std::string &path = sm_.path(file_id);
    // Split into directory + filename so the DIFile records both
    // halves separately, which is what DWARF consumers expect.
    std::string dir = ".";
    std::string filename = path;
    auto slash = path.find_last_of('/');
    if (slash != std::string::npos) {
      dir = path.substr(0, slash);
      filename = path.substr(slash + 1);
    }
    llvm::DIFile *f = dib_->createFile(filename, dir);
    file_cache_[file_id] = f;
    return f;
  }

  // String literal pool: symbol id → owning GlobalVariable. The byte
  // contents live in the interner; we only track the LLVM global here.
  std::unordered_map<u32, llvm::GlobalVariable *> str_pool_;
  u32 next_str_ = 0;

  // mangled-name → llvm::Function for everything we've created so far
  // (Sail-defined functions, externs, and auto-declared callees).
  std::unordered_map<std::string, llvm::Function *> fn_table_;
  // mangled-name → SType return type for callee return-type recovery
  // (matches the original code's func_return_ty_).
  std::unordered_map<std::string, SType> func_return_ty_;
  // SIR parameter types for each declared function, keyed by name.
  std::unordered_map<std::string, std::vector<SType>> func_param_ty_;
  // Set of mangled names that take a `ModelState*` as their first
  // parameter. Populated for every Sail function (declare_functions,
  // lazy_declare_callee). Externs declared via declare_externs are
  // stateless C runtime helpers and are NOT in this set, so the call
  // lowering knows whether to prepend the current state pointer.
  std::unordered_set<std::string> takes_state_;
  // Functions whose return type is a struct with >2 elements. These
  // use an explicit output-pointer parameter (sret) instead of
  // returning the struct by value, because LLVM's first-class
  // aggregate return convention disagrees with the C ABI for >2-
  // element structs. Using sret is target-independent and avoids
  // platform-specific ABI packing.
  std::unordered_set<std::string> sret_fns_;
  // Cached lbits LLVM struct type (lazily built by lbits_llvm_type).
  llvm::StructType *lbits_ty_ = nullptr;

  // The %ModelState LLVM struct type, built once at the top of run()
  // from module_.registers. Sail registers are lowered to fields of
  // this struct; RegLoad/RegStore become getelementptr+load/store
  // through the per-function state pointer below. Replaces the old
  // module-level register globals so multiple Model instances can
  // coexist in the same process.
  llvm::StructType *state_struct_ty_ = nullptr;
  // Sail register Symbol id → field index in state_struct_ty_.
  std::unordered_map<u32, unsigned> reg_field_idx_;
  // The first LLVM argument of the function currently being emitted —
  // a `ptr` to the caller's ModelState. RegLoad/RegStore and Call (for
  // sail-to-sail edges) read it. Reset on every emit_function entry.
  llvm::Value *cur_state_arg_ = nullptr;
  // For sret functions: pointer to the output struct. Set by
  // emit_function from the first LLVM argument.
  llvm::Value *cur_sret_ptr_ = nullptr;

  // Per-function value table. ValueIds are dense (0..n) within a
  // function, so use parallel vectors instead of unordered_maps.
  // value_map_[v] is the LLVM SSA value bound to id v (nullptr if
  // unbound, e.g. dead-code skipped); sty_[v] is the SIR-level type.
  // Both are cleared and resized at the start of each emit_function.
  std::vector<llvm::Value *> value_map_;
  std::vector<SType> sty_;

  // Grow value_map_ / sty_ so they cover ValueId `v`. Both side tables
  // are kept the same length so a later index of either is in-bounds.
  void ensure_value_id_capacity(ValueId v) {
    if (v >= value_map_.size()) {
      value_map_.resize(v + 1, nullptr);
      sty_.resize(v + 1);
    }
  }
  // Resize both side tables to fit `v` and stash the (value, ty) pair.
  void bind_value(ValueId v, llvm::Value *val, SType ty) {
    if (v == kInvalidValue)
      return;
    ensure_value_id_capacity(v);
    value_map_[v] = val;
    sty_[v] = ty;
  }
  // Same, but only updates the type slot — used by the few sites that
  // refine the type later (e.g. Call return type recovery).
  void record_sty(ValueId v, SType ty) {
    if (v == kInvalidValue)
      return;
    ensure_value_id_capacity(v);
    sty_[v] = ty;
  }

  // Helpers ----------------------------------------------------------------

  llvm::ArrayType *lbits_data_type() {
    return llvm::ArrayType::get(int_ty(64), CppAbiMetadata::lbits_words);
  }

  // The LLVM struct type matching the C `lbits` layout:
  // { uint64_t len; uint64_t bits[16]; }
  llvm::StructType *lbits_llvm_type() {
    if (!lbits_ty_)
      lbits_ty_ = llvm::StructType::create(
          *ctx_, {int_ty(64), lbits_data_type()}, "sail.lbits");
    return lbits_ty_;
  }

  // Map an SType to an llvm::Type *. Pass `for_value=true` to substitute
  // Unit with i64 (since `void` is only legal as a return type).
  llvm::Type *llvm_type(SType t, bool for_value = false) {
    switch (t.k) {
    case SKind::Unit:
      return for_value ? (llvm::Type *)int_ty(64)
                       : llvm::Type::getVoidTy(*ctx_);
    case SKind::Bool:
      return int_ty(1);
    case SKind::FInt:
    case SKind::FBits: {
      u32 w = t.width ? t.width : 64;
      if (w > 65535)
        w = 64;
      return llvm::IntegerType::get(*ctx_, w);
    }
    case SKind::LBits:
      return lbits_llvm_type();
    case SKind::Str:
      return ptr_ty();
    case SKind::Vector: {
      u32 n = t.width ? t.width : 1;
      SType e = (t.elems && t.n_elems > 0) ? t.elems[0] : st(SKind::FInt, 64);
      return llvm::ArrayType::get(value_llvm_type(e), n);
    }
    case SKind::Tuple: {
      u32 n = t.n_elems > 256 ? 0 : t.n_elems;
      return variant_payload_type(std::vector<SType>(t.elems, t.elems + n));
    }
    case SKind::Union:
      return union_storage_type(t.struct_name_id);
    case SKind::List:
      // Only ListCons and ListHead need the element's layout.
      return ptr_ty();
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
  llvm::StructType *union_storage_type(u32 union_name_id) {
    auto it = union_storage_cache_.find(union_name_id);
    if (it != union_storage_cache_.end())
      return it->second;
    std::string name = "sail.union." + std::to_string(union_name_id);
    llvm::StructType *st_ty = llvm::StructType::create(*ctx_, name);
    union_storage_cache_[union_name_id] = st_ty;
    auto info_it = module_.union_info.find(union_name_id);
    u64 max_bytes = 0;
    if (info_it != module_.union_info.end()) {
      const llvm::DataLayout &dl = mod_->getDataLayout();
      for (const auto &variant : info_it->second) {
        llvm::StructType *vt = variant_payload_type(variant);
        if (!vt || vt->isOpaque())
          continue;
        u64 sz = dl.getTypeAllocSize(vt).getFixedValue();
        max_bytes = std::max(max_bytes, sz);
      }
    }
    if (max_bytes == 0)
      max_bytes = 1; // empty union: still need a slot
    // Use i128-word padding for the payload instead of [N x i8].
    // An array payload ([8 x i8]) causes LLVM to classify the
    // struct as MEMORY in the x86-64 ABI, forcing an sret return
    // instead of register return. Since union payloads are
    // accessed via pointer casts (GEP + bitcast), i128 padding
    // ensures 16-byte alignment for i128 fields.
    u64 n_words = (max_bytes + 15) / 16;
    llvm::Type *payload_ty;
    if (n_words == 1)
      payload_ty = int_ty(128);
    else
      payload_ty = llvm::ArrayType::get(int_ty(128), n_words);
    std::vector<llvm::Type *> fields = {
        int_ty(64),
        payload_ty,
    };
    st_ty->setBody(fields);
    // Stash the payload byte size on the SModule so the wrapper-
    // emit pass can size the C++ tagged-union storage byte-for-
    // byte the same way. The two surfaces have to agree on the
    // payload buffer width or the .o would scribble past the
    // end when storing a wide variant.
    cpp_abi_->union_payload_size[union_name_id] = max_bytes;
    return st_ty;
  }

  // LLVM struct type for one variant's payload tuple. Variants with no
  // payload return a literal `{}` (zero-sized struct). Cached per
  // (union name id, variant tag) pair via the storage cache below.
  llvm::StructType *variant_payload_type(const std::vector<SType> &fields) {
    std::vector<llvm::Type *> ll_fields;
    ll_fields.reserve(fields.size());
    for (const SType &f : fields) {
      llvm::Type *ft = value_llvm_type(f);
      // Widen sub-byte integer types to i8 so struct field layout
      // matches the C++ ABI. Without this, i1/i4 fields pack
      // tightly in LLVM but the C++ wrapper uses uint8_t/bool,
      // causing offset mismatches (e.g. seg_db at wrong byte).
      if (ft->isIntegerTy() && ft->getIntegerBitWidth() < 8)
        ft = int_ty(8);
      ll_fields.push_back(ft);
    }
    return llvm::StructType::get(*ctx_, ll_fields);
  }

  std::unordered_map<u32, llvm::StructType *> union_storage_cache_;

  // Value-position substitution: Unit has no SSA representation, so
  // we pretend it's an i64 whenever a concrete value type is required.
  static SType value_sty(SType t) {
    return t.k == SKind::Unit ? st(SKind::FInt, 64) : t;
  }

  // Convenience: llvm_type() in value position, with the Unit→i64
  // substitution already applied. Replaces the recurring pattern
  //   llvm_type(i.ty.k == SKind::Unit ? st(SKind::FInt, 64) : i.ty,
  //             /*for_value=*/true);
  llvm::Type *value_llvm_type(SType t) {
    return llvm_type(value_sty(t), /*for_value=*/true);
  }

  static u32 type_width(SType t) {
    switch (t.k) {
    case SKind::Bool:
      return 1;
    case SKind::FBits:
    case SKind::FInt:
      return t.width ? t.width : 64;
    default:
      return 0;
    }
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
    if (v == kInvalidValue || v >= value_map_.size() || !value_map_[v])
      return zero_or_undef(expected);
    return value_map_[v];
  }

  // Convenience: val_for + coerce_to. Used by every operand site that
  // needs the SSA value of `v` at LLVM type `want` — Neg / Not, the
  // ZExt/SExt/Trunc src lowering, the Ret coercion, the Store value
  // coercion, etc. Returns a zero placeholder when `v` isn't bound.
  llvm::Value *val_at(llvm::IRBuilder<> &b, ValueId v, llvm::Type *want) {
    return coerce_to(b, val_for(v, want), want);
  }

  // Spill a vector SSA value onto the stack and GEP to one element.
  // Shared between VecAccess and VecUpdate, which both need a
  // (slot, element-pointer) pair to read or write element `idx_vid`
  // of the vector value held by `vec_vid`. The returned slot is the
  // alloca'd copy; VecUpdate still needs it to reload the mutated
  // vector afterwards.
  std::pair<llvm::Value *, llvm::Value *> vec_elem_slot(llvm::IRBuilder<> &b,
                                                        SType vec_ty,
                                                        ValueId vec_vid,
                                                        ValueId idx_vid) {
    llvm::Type *vec_llvm = llvm_type(vec_ty);
    llvm::Type *i64 = int_ty(64);
    llvm::Value *vec_val = as_or_undef(val_for(vec_vid, vec_llvm), vec_llvm);
    llvm::Value *idx = coerce_to(b, val_for(idx_vid, i64), i64);
    // Reuse a per-type spill slot to avoid accumulating large allocas
    // (e.g. [32 x i512] = 2KB per ZMM register array access).
    auto &slot_ref = vec_spill_slots_[vec_llvm];
    if (!slot_ref) {
      llvm::IRBuilder<> entry_b(
          &b.GetInsertBlock()->getParent()->getEntryBlock(),
          b.GetInsertBlock()->getParent()->getEntryBlock().begin());
      slot_ref = entry_b.CreateAlloca(vec_llvm);
    }
    llvm::Value *slot = slot_ref;
    b.CreateStore(vec_val, slot);
    llvm::Value *zero = llvm::ConstantInt::get(i64, 0);
    llvm::Value *gep = b.CreateGEP(vec_llvm, slot, {zero, idx});
    return {slot, gep};
  }

  // Resolve a union-typed SSA operand to its (storage StructType,
  // value-with-corrected-type) pair. Used by both UnionTag (which
  // extracts the leading tag field) and UnionGetField (which spills
  // the value into a slot to read out a payload). The returned value
  // is `as_or_undef`-coerced so the caller can ExtractValue without
  // worrying about a type mismatch.
  std::pair<llvm::StructType *, llvm::Value *> load_union_value(ValueId vid) {
    SType union_ty = sty_for(vid);
    llvm::StructType *storage = union_storage_type(union_ty.struct_name_id);
    llvm::Value *uv = as_or_undef(val_for(vid, storage), storage);
    return {storage, uv};
  }

  // Look up the per-variant payload field list for a union value.
  // Shared by UnionMake and UnionGetField, which both need to index
  // into SModule::union_info by (union name id, variant tag).
  const std::vector<SType> *lookup_variant_fields(u32 union_name_id,
                                                  i64 variant_tag) {
    auto it = module_.union_info.find(union_name_id);
    if (it == module_.union_info.end())
      return nullptr;
    if (size_t(variant_tag) >= it->second.size())
      return nullptr;
    return &it->second[size_t(variant_tag)];
  }

  // Build an aggregate (struct or array) by inserting each `args[k]`,
  // coerced into the field type returned by `field_ty(k)`. Used by
  // MakeTuple, VecLit, and UnionMake — every site that walks an
  // SInstr's args list and shoves them into an LLVM aggregate.
  template <typename FieldTyFn>
  llvm::Value *insert_into_aggregate(llvm::IRBuilder<> &b, llvm::Type *agg_ty,
                                     const std::vector<ValueId> &args,
                                     unsigned field_count, FieldTyFn field_ty) {
    llvm::Value *agg = llvm::UndefValue::get(agg_ty);
    for (u32 k = 0, n = std::min<u32>(args.size(), field_count); k < n; k++) {
      llvm::Type *ft = field_ty(k);
      llvm::Value *v = coerce_field(b, val_for(args[k], ft), ft);
      agg = b.CreateInsertValue(agg, v, k);
    }
    return agg;
  }

  // Coerce a value into a target aggregate-element type. Integer fields
  // get a width-correcting zext/trunc; pointer fields accept integer
  // sources via inttoptr (e.g. string pointers round-tripped through a
  // 64-bit exception register). Other mismatches fall back to null so
  // insertvalue stays well-typed. Used by MakeTuple / VecLit /
  // VecUpdate / UnionMake when shoving SSA values into struct or
  // array slots.
  llvm::Value *coerce_field(llvm::IRBuilder<> &b, llvm::Value *v,
                            llvm::Type *ft) {
    if (ft->isIntegerTy())
      return coerce_to(b, v, ft);
    if (v->getType() == ft)
      return v;
    if (ft->isPointerTy() && v->getType()->isIntegerTy())
      return b.CreateIntToPtr(v, ft);
    if (ft->isIntegerTy() && v->getType()->isPointerTy())
      return b.CreatePtrToInt(v, ft);
    return llvm::Constant::getNullValue(ft);
  }

  // Opaque pointer type in the default address space. Used everywhere
  // SIR loads/stores need a pointer operand.
  llvm::PointerType *ptr_ty() { return llvm::PointerType::get(*ctx_, 0); }

  // Build an LLVM IntegerType for the given width, defaulting to 64
  // when the width is zero (which it is for sentinel SIR types like
  // an unspecified-width FInt). Used by every integer-binop site.
  llvm::IntegerType *int_ty(u32 width) {
    return llvm::IntegerType::get(*ctx_, width ? width : 64);
  }

  // Map an SIR binop opcode to its LLVM BinaryOps counterpart. Used by
  // the Add..Xor case in emit_instr; pulled out so the case body stays
  // a single CreateBinOp call.
  static llvm::Instruction::BinaryOps binop_for_kind(IKind k) {
    using BO = llvm::Instruction::BinaryOps;
    switch (k) {
    case IKind::Add:
      return BO::Add;
    case IKind::Sub:
      return BO::Sub;
    case IKind::Mul:
      return BO::Mul;
    case IKind::SDiv:
      return BO::SDiv;
    case IKind::SRem:
      return BO::SRem;
    case IKind::UDiv:
      return BO::UDiv;
    case IKind::URem:
      return BO::URem;
    case IKind::Shl:
      return BO::Shl;
    case IKind::LShr:
      return BO::LShr;
    case IKind::AShr:
      return BO::AShr;
    case IKind::And:
      return BO::And;
    case IKind::Or:
      return BO::Or;
    case IKind::Xor:
      return BO::Xor;
    default:
      return BO::Add;
    }
  }

  // Same idea for SIR icmp opcodes → LLVM CmpInst predicates.
  static llvm::CmpInst::Predicate predicate_for_kind(IKind k) {
    using P = llvm::CmpInst::Predicate;
    switch (k) {
    case IKind::ICmpEq:
      return P::ICMP_EQ;
    case IKind::ICmpNe:
      return P::ICMP_NE;
    case IKind::ICmpSLt:
      return P::ICMP_SLT;
    case IKind::ICmpSLe:
      return P::ICMP_SLE;
    case IKind::ICmpSGt:
      return P::ICMP_SGT;
    case IKind::ICmpSGe:
      return P::ICMP_SGE;
    case IKind::ICmpULt:
      return P::ICMP_ULT;
    case IKind::ICmpULe:
      return P::ICMP_ULE;
    case IKind::ICmpUGt:
      return P::ICMP_UGT;
    case IKind::ICmpUGe:
      return P::ICMP_UGE;
    default:
      return P::ICMP_EQ;
    }
  }

  // Pass v through unchanged if its type already matches `expected`,
  // otherwise return an UndefValue of `expected`. Used by sites that
  // want to extract fields out of a tuple/union value but can't do so
  // safely if the value's apparent type drifted from what we expect.
  llvm::Value *as_or_undef(llvm::Value *v, llvm::Type *expected) {
    return v->getType() == expected ? v : llvm::UndefValue::get(expected);
  }

  // Load both args of a binary integer SInstr, coerced to a shared
  // IntegerType `ity`. Shared by the binop and icmp dispatch arms in
  // emit_instr — every arithmetic / comparison opcode needs the same
  // pair on its two operands.
  //
  // For FInt operands (Sail mathematical integers), widening uses SExt
  // to preserve the value in two's complement. For FBits operands
  // (bitvectors), widening uses ZExt to preserve the bit pattern.
  std::pair<llvm::Value *, llvm::Value *>
  load_int_binop_args(llvm::IRBuilder<> &b, const SInstr &i, llvm::Type *ity) {
    auto load_arg = [&](ValueId vid) -> llvm::Value * {
      llvm::Value *v = val_for(vid, ity);
      if (!v)
        return zero_or_undef(ity);
      llvm::Type *have = v->getType();
      if (have == ity)
        return v;
      if (have->isIntegerTy() && ity->isIntegerTy()) {
        unsigned hw = have->getIntegerBitWidth();
        unsigned ww = ity->getIntegerBitWidth();
        if (hw == ww)
          return b.CreateBitCast(v, ity);
        if (hw > ww)
          return b.CreateTrunc(v, ity);
        // Widening: SExt for int (value preservation), ZExt for bits.
        SType st = sty_for(vid);
        if (st.k == SKind::FInt)
          return b.CreateSExt(v, ity);
        return b.CreateZExt(v, ity);
      }
      return coerce_to(b, v, ity);
    };
    return {load_arg(i.args[0]), load_arg(i.args[1])};
  }

  // Coerce v to type want by inserting zext/trunc/bitcast/null as needed.
  // Used at icmp/binop/call sites that need their operands at a specific
  // width.
  llvm::Value *coerce_to(llvm::IRBuilder<> &b, llvm::Value *v,
                         llvm::Type *want) {
    if (v == nullptr)
      return zero_or_undef(want);
    llvm::Type *have = v->getType();
    if (have == want)
      return v;
    // Integer ↔ integer width changes.
    if (have->isIntegerTy() && want->isIntegerTy()) {
      unsigned hw = have->getIntegerBitWidth();
      unsigned ww = want->getIntegerBitWidth();
      if (hw == ww)
        return b.CreateBitCast(v, want);
      if (hw < ww)
        return b.CreateZExt(v, want);
      return b.CreateTrunc(v, want);
    }
    // Pointer ↔ pointer (opaque): pass through.
    if (have->isPointerTy() && want->isPointerTy())
      return v;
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

  // Extract a fixed-width bitvector from an lbits struct stored at `ptr`.
  // Loads all needed 64-bit words from the lbits bits[] array, combines
  // them into a single iN value, and truncates to N bits.
  llvm::Value *lbits_to_fbits(llvm::IRBuilder<> &b, llvm::Value *ptr,
                              u32 width) {
    u32 w = width ? width : 64;
    // GEP into the bits array: ptr->bits[0]
    llvm::Value *bits0_ptr =
        b.CreateStructGEP(lbits_llvm_type(), ptr, 1);
    llvm::Value *elem0_ptr = b.CreateConstInBoundsGEP2_32(
        lbits_data_type(), bits0_ptr, 0, 0);
    llvm::Value *lo = b.CreateLoad(int_ty(64), elem0_ptr);
    if (w <= 64) {
      return b.CreateTrunc(lo, int_ty(w));
    }
    // For widths > 64, load all needed words and combine.
    u32 n_words = (w + 63) / 64;
    llvm::Value *result = b.CreateZExt(lo, int_ty(w));
    for (u32 i = 1; i < n_words; i++) {
      llvm::Value *elem_ptr = b.CreateConstInBoundsGEP2_32(
          lbits_data_type(), bits0_ptr, 0, i);
      llvm::Value *word = b.CreateLoad(int_ty(64), elem_ptr);
      llvm::Value *word_wide = b.CreateZExt(word, int_ty(w));
      llvm::Value *shifted = b.CreateShl(word_wide,
          llvm::ConstantInt::get(int_ty(w), 64 * i));
      result = b.CreateOr(result, shifted);
    }
    return result;
  }

  // Build an lbits struct on the stack from a fixed-width bitvector value.
  // Stores len = width and all 64-bit words of the value into the lbits
  // bits[] array.
  // Returns a pointer to the stack-allocated lbits.

  // Per-function, per-type spill slots for vector element access.
  // Avoids creating a new alloca for every VecAccess/VecUpdate on
  // large arrays (e.g. [32 x i512] for the ZMM register file).
  std::unordered_map<llvm::Type *, llvm::AllocaInst *> vec_spill_slots_;

  llvm::Value *fbits_to_lbits(llvm::IRBuilder<> &b, llvm::Value *val,
                              u32 width) {
    u32 w = width ? width : 64;
    llvm::IRBuilder<> entry_b(
        &b.GetInsertBlock()->getParent()->getEntryBlock(),
        b.GetInsertBlock()->getParent()->getEntryBlock().begin());
    llvm::AllocaInst *alloca = entry_b.CreateAlloca(lbits_llvm_type());
    // Zero-initialize the struct.
    b.CreateMemSet(alloca, b.getInt8(0),
                   b.getInt64(8 + 8 * CppAbiMetadata::lbits_words),
                   llvm::MaybeAlign());
    // Store len.
    llvm::Value *len_ptr = b.CreateStructGEP(lbits_llvm_type(), alloca, 0);
    b.CreateStore(llvm::ConstantInt::get(int_ty(64), w), len_ptr);
    // Store bits[0].
    llvm::Value *bits_ptr = b.CreateStructGEP(lbits_llvm_type(), alloca, 1);
    llvm::Value *elem0_ptr = b.CreateConstInBoundsGEP2_32(
        lbits_data_type(), bits_ptr, 0, 0);
    if (w <= 64) {
      llvm::Value *v64 = b.CreateZExt(val, int_ty(64));
      b.CreateStore(v64, elem0_ptr);
    } else {
      // Store all 64-bit words of the wide bitvector.
      u32 n_words = (w + 63) / 64;
      for (u32 i = 0; i < n_words; i++) {
        llvm::Value *word_ptr = b.CreateConstInBoundsGEP2_32(
            lbits_data_type(), bits_ptr, 0, i);
        llvm::Value *word;
        if (i == 0) {
          word = b.CreateTrunc(val, int_ty(64));
        } else {
          word = b.CreateLShr(val, llvm::ConstantInt::get(
                                       int_ty(w), 64 * i));
          word = b.CreateTrunc(word, int_ty(64));
        }
        b.CreateStore(word, word_ptr);
      }
    }
    return alloca;
  }

  // Setup phase ------------------------------------------------------------

  void collect_strings() {
    for (const auto &fn : module_.functions) {
      for (const auto &i : fn.instrs) {
        if (i.k == IKind::ConstStr && i.str_val.valid())
          str_pool_.try_emplace(i.str_val.id, nullptr);
      }
    }
  }

  void emit_string_globals() {
    for (auto &kv : str_pool_) {
      std::string content(interner_.str(Symbol{kv.first}));
      content.push_back('\0');
      auto *arr_ty = llvm::ArrayType::get(int_ty(8), content.size());
      auto *init = llvm::ConstantDataArray::getString(
          *ctx_, llvm::StringRef(content.data(), content.size()),
          /*AddNull=*/false);
      std::string name = std::format(".str.{}", next_str_++);
      auto *gv = new llvm::GlobalVariable(*mod_, arr_ty, /*isConstant=*/true,
                                          llvm::GlobalValue::PrivateLinkage,
                                          init, name);
      gv->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
      kv.second = gv;
    }
  }

  // Build the %ModelState LLVM struct type from module_.registers and
  // populate reg_field_idx_ so RegLoad/RegStore can locate each
  // register inside the per-instance state. Also emit a constant
  // global `__sail_state_size` that the runtime reads to allocate a
  // fresh ModelState — sailc owns the layout, so the runtime never
  // needs to know the field list, only the total byte size.
  void build_state_type() {
    std::vector<llvm::Type *> fields;
    fields.reserve(module_.registers.size());
    reg_field_idx_.clear();
    unsigned idx = 0;
    for (const auto &r : module_.registers) {
      fields.push_back(value_llvm_type(r.ty));
      reg_field_idx_[r.name.id] = idx++;
    }
    state_struct_ty_ = llvm::StructType::create(*ctx_, fields, "ModelState");

    auto *i64 = llvm::Type::getInt64Ty(*ctx_);
    const llvm::DataLayout &dl = mod_->getDataLayout();
    uint64_t size = dl.getTypeAllocSize(state_struct_ty_);
    // Empty ModelState (test programs with no registers) lowers to a
    // 1-byte struct in LLVM; emit at least 1 so calloc(1, size) works.
    if (size == 0)
      size = 1;

    // Helper: emit `i64 <name>(void) { return <constant>; }`. We use
    // functions rather than global constants for two reasons:
    // (1) the runtime library's weak fallback for __sail_state_size
    //     gets constant-folded inside rt_main.c by clang otherwise;
    //     using a function defeats the inliner across TUs.
    // (2) per-register offset accessors compose cleanly into a
    //     single extern "C" header that hand-written C harnesses
    //     can declare and call without needing to know the .o's
    //     internal symbol naming or layout.
    auto emit_const_fn = [&](const std::string &name, uint64_t value) {
      auto *fn_ty = llvm::FunctionType::get(i64, {}, /*isVarArg=*/false);
      auto *fn = llvm::Function::Create(
          fn_ty, llvm::GlobalValue::ExternalLinkage, name, mod_.get());
      auto *bb = llvm::BasicBlock::Create(*ctx_, "entry", fn);
      llvm::IRBuilder<> b(bb);
      b.CreateRet(llvm::ConstantInt::get(i64, value));
    };

    emit_const_fn("__sail_state_size", size);

    // One offset accessor per Sail register, named
    // `__sail_off_<zencode(register_name)>`. The hand-written
    // C harnesses (test/sail_x86/main.c, etc.) call these once at
    // startup to cache offsets and then read/write registers
    // through `*(T *)((char *)state + offset)`. This decouples the
    // C harness from the C++ class API: the same scheme works for
    // scalar registers (RIP), arrays (GPR), and aggregate types
    // (SegCache) without the harness having to express the field
    // types as C++.
    const llvm::StructLayout *sl = dl.getStructLayout(state_struct_ty_);
    for (const auto &kv : reg_field_idx_) {
      u32 reg_id = kv.first;
      unsigned idx = kv.second;
      uint64_t off = sl->getElementOffset(idx);
      std::string accessor = std::string("__sail_off_") +
                             zencode(interner_.str(Symbol{reg_id}));
      emit_const_fn(accessor, off);
    }

    // Stash the layout back on the SModule so the wrapper-emit
    // pass can stamp matching `static_assert(offsetof / sizeof)`
    // lines into the generated header. The offsets vector runs
    // parallel to module_.registers (same index order); the size
    // mirrors what __sail_state_size() returns at runtime.
    cpp_abi_->state_layout.size = size;
    size_t n = module_.registers.size();
    cpp_abi_->state_layout.field_offsets.assign(n, 0);
    cpp_abi_->state_layout.field_sizes.assign(n, 0);
    cpp_abi_->state_layout.field_aligns.assign(n, 0);
    for (size_t i = 0; i < n; i++) {
      cpp_abi_->state_layout.field_offsets[i] = sl->getElementOffset(unsigned(i));
      llvm::Type *ft = state_struct_ty_->getElementType(unsigned(i));
      cpp_abi_->state_layout.field_sizes[i] =
          dl.getTypeAllocSize(ft).getFixedValue();
      cpp_abi_->state_layout.field_aligns[i] = dl.getABITypeAlign(ft).value();
    }
  }

  // Create (or look up) an LLVM Function with the given mangled name
  // and SIR signature. Idempotent: a second call with an already-known
  // name returns the cached Function without touching the module.
  // Shared by declare_externs / declare_functions / lazy_declare_callee.
  //
  // If `with_state` is true, the function takes a `ptr` (ModelState*)
  // as its first parameter ahead of the SIR-declared params. Sail
  // functions are state-taking; runtime externs (sail_print_endline,
  // pow2, ...) are not. Lazy callees default to state-taking — they
  // are by definition Sail callees that just weren't pre-declared,
  // since every C extern goes through declare_externs.
  // C / C++ ABI crossings need sret for the aggregate shapes whose
  // OCaml-Sail wrapper surface is out-pointer based. Sail-defined
  // functions can keep LLVM's native aggregate returns because both
  // caller and callee are generated in the same module.
  bool needs_sret(SType ret_ty, bool c_abi_boundary) {
    if (ret_ty.k == SKind::Tuple && ret_ty.n_elems > 2)
      return true;
    if (c_abi_boundary && ret_ty.k == SKind::Tuple &&
        ret_ty.struct_name_id != 0)
      return true;
    if (c_abi_boundary && ret_ty.k == SKind::Union)
      return true;
    if (ret_ty.k == SKind::LBits)
      return true;
    // Union storage is {i64 tag, i128 payload} = 24 bytes, which
    // exceeds the 16-byte register-return limit on x86-64. Without
    // sret the caller and callee disagree on the return convention.
    if (ret_ty.k == SKind::Union)
      return true;
    return false;
  }

  llvm::Function *declare_fn(const std::string &name,
                             const std::vector<SType> &param_tys, SType ret_ty,
                             bool with_state, bool c_abi_boundary = false,
                             llvm::GlobalValue::LinkageTypes linkage =
                                 llvm::GlobalValue::ExternalLinkage) {
    auto it = fn_table_.find(name);
    if (it != fn_table_.end())
      return it->second;

    bool use_sret = needs_sret(ret_ty, c_abi_boundary);

    std::vector<llvm::Type *> params;
    params.reserve(param_tys.size() + (with_state ? 1 : 0) +
                   (use_sret ? 1 : 0));
    // output pointer comes first (before state)
    if (use_sret)
      params.push_back(llvm::PointerType::getUnqual(*ctx_));
    if (with_state)
      params.push_back(llvm::PointerType::getUnqual(*ctx_));
    for (const SType &p : param_tys) {
      if (p.k == SKind::LBits)
        params.push_back(llvm::PointerType::getUnqual(*ctx_));
      else
        params.push_back(value_llvm_type(p));
    }

    llvm::Type *ll_ret =
        use_sret ? llvm::Type::getVoidTy(*ctx_) : llvm_type(ret_ty);
    auto *fty = llvm::FunctionType::get(ll_ret, params, /*isVarArg=*/false);
    auto *fn = llvm::Function::Create(fty, linkage, name, mod_.get());
    if (use_sret)
      fn->addParamAttr(0, llvm::Attribute::get(
                              *ctx_, llvm::Attribute::StructRet,
                              llvm_type(ret_ty)));
    // Add byval attribute for LBits parameters so the x86-64 ABI
    // passes the 136-byte struct by hidden reference, matching clang's
    // calling convention for large struct parameters.
    {
      unsigned pi = (use_sret ? 1 : 0) + (with_state ? 1 : 0);
      for (const SType &p : param_tys) {
        if (p.k == SKind::LBits)
          fn->addParamAttr(pi, llvm::Attribute::getWithByValType(
                                   *ctx_, lbits_llvm_type()));
        pi++;
      }
    }
    fn_table_[name] = fn;
    func_return_ty_[name] = ret_ty;
    func_param_ty_[name] = param_tys;
    if (with_state)
      takes_state_.insert(name);
    if (use_sret)
      sret_fns_.insert(name);
    return fn;
  }

  void declare_externs() {
    // declare_fn is idempotent — it returns the cached llvm::Function
    // on a name collision — so duplicate extern decls fall through
    // without us needing a separate "seen" set here.
    for (const auto &e : module_.externs)
      declare_fn(std::string(interner_.str(e.name)), e.params, e.ret,
                 /*with_state=*/false, /*c_abi_boundary=*/true);
  }

  bool is_required_export(std::string_view raw_name) {
    if (raw_name == "main" || raw_name == "sail_register_init")
      return true;
    auto dollar = raw_name.find('$');
    std::string_view base =
        (dollar == std::string_view::npos) ? raw_name : raw_name.substr(0, dollar);
    for (u32 id : cpp_abi_->exported_funcs) {
      if (interner_.str(Symbol{id}) == base)
        return true;
    }
    return false;
  }

  void declare_functions() {
    for (const auto &fn : module_.functions) {
      llvm::GlobalValue::LinkageTypes linkage =
          is_required_export(interner_.str(fn.name))
              ? llvm::GlobalValue::ExternalLinkage
              : llvm::GlobalValue::InternalLinkage;
      declare_fn(zencode(interner_.str(fn.name)), fn.param_tys,
                 fn.return_ty, /*with_state=*/true,
                 /*c_abi_boundary=*/false, linkage);
    }
  }

  // A large LLVM integer may be split across registers and the stack,
  // while a C++ struct of the same size is passed entirely in memory.
  // Keep all Sail-to-Sail calls native and adapt just the C++ entry point.
  void emit_bit_bridge(const SFunction &fn) {
    const auto indirect = CppAbiMetadata::indirect_bits;
    bool out = indirect(fn.return_ty);
    if (!out && !std::any_of(fn.param_tys.begin(), fn.param_tys.end(), indirect))
      return;

    auto *impl = fn_table_.at(zencode(interner_.str(fn.name)));
    if (impl->hasLocalLinkage())
      return;
    // State and any existing sret pointer precede the Sail arguments.
    unsigned prefix = impl->arg_size() - fn.param_tys.size();
    auto by_pointer = [&](unsigned i) {
      return i >= prefix && indirect(fn.param_tys[i - prefix]);
    };
    std::vector<llvm::Type *> params;
    if (out)
      params.push_back(ptr_ty());
    for (auto &arg : impl->args())
      params.push_back(by_pointer(arg.getArgNo()) ? ptr_ty() : arg.getType());
    auto *ret = out ? llvm::Type::getVoidTy(*ctx_) : impl->getReturnType();
    auto *bridge = llvm::Function::Create(
        llvm::FunctionType::get(ret, params, false),
        llvm::GlobalValue::ExternalLinkage, "__sail_cpp_" + impl->getName(),
        mod_.get());
    cpp_abi_->bit_bridges[fn.name.id] = bridge->getName().str();

    llvm::IRBuilder<> b(llvm::BasicBlock::Create(*ctx_, "entry", bridge));
    std::vector<llvm::Value *> args;
    for (auto &arg : impl->args()) {
      unsigned i = arg.getArgNo();
      llvm::Value *v = bridge->getArg(i + out);
      if (by_pointer(i))
        v = b.CreateLoad(arg.getType(), v);
      args.push_back(v);
    }
    llvm::CallInst *call = b.CreateCall(impl, args);
    call->setAttributes(impl->getAttributes());
    if (out)
      b.CreateStore(call, bridge->getArg(0));
    if (ret->isVoidTy())
      b.CreateRetVoid();
    else
      b.CreateRet(call);
  }

  void emit_public_aliases() {
    std::unordered_map<std::string, const SFunction *> alias_target;
    std::unordered_set<std::string> ambiguous;
    std::unordered_set<std::string> exact_defs;
    for (const auto &fn : module_.functions) {
      std::string_view raw_name = interner_.str(fn.name);
      if (!is_required_export(raw_name))
        continue;
      auto dollar = raw_name.find('$');
      if (dollar == std::string_view::npos) {
        exact_defs.insert(std::string(raw_name));
        continue;
      }
      std::string base(raw_name.substr(0, dollar));
      if (ambiguous.contains(base))
        continue;
      auto [it, inserted] = alias_target.emplace(base, &fn);
      if (!inserted) {
        alias_target.erase(it);
        ambiguous.insert(base);
      }
    }

    for (const auto &[base, target] : alias_target) {
      if (!target || exact_defs.contains(base))
        continue;
      std::string impl_name = zencode(interner_.str(target->name));
      auto impl_it = fn_table_.find(impl_name);
      if (impl_it == fn_table_.end() || !impl_it->second)
        continue;
      llvm::Function *impl = impl_it->second;
      std::string alias_name = zencode(base);
      if (fn_table_.contains(alias_name))
        continue;
      llvm::Function *wrapper = declare_fn(
          alias_name, target->param_tys, target->return_ty,
          /*with_state=*/true, /*c_abi_boundary=*/false,
          llvm::GlobalValue::ExternalLinkage);
      auto *bb = llvm::BasicBlock::Create(*ctx_, "entry", wrapper);
      llvm::IRBuilder<> b(bb);
      std::vector<llvm::Value *> args;
      args.reserve(wrapper->arg_size());
      for (llvm::Argument &arg : wrapper->args())
        args.push_back(&arg);
      llvm::CallInst *call = b.CreateCall(impl, args);
      call->setCallingConv(impl->getCallingConv());
      if (wrapper->getReturnType()->isVoidTy())
        b.CreateRetVoid();
      else
        b.CreateRet(call);
    }
  }

  // Lazily declare a callee whose signature isn't otherwise known
  // (e.g. a `val` declaration in the Sail source whose body lives in
  // a hand-written C file rather than in the runtime extern table).
  // Every Sail-defined function is pre-declared by declare_functions,
  // so anything reaching this path is by elimination a user-provided
  // extern. User externs always take a state pointer as their first
  // argument, matching OCaml Sail's calling convention where externs
  // are class methods.
  llvm::Function *lazy_declare_callee(const std::string &callee,
                                      const SInstr &call) {
    auto it = fn_table_.find(callee);
    if (it != fn_table_.end())
      return it->second;

    // Start from call-site expression types, then override with
    // val-declaration types where available. The val declaration
    // is authoritative for parameter widths (call-site types may
    // be wider due to Sail polymorphism), but sailc may elide
    // unit params that the val declares — so we keep the call-
    // site param COUNT and only narrow the TYPES.
    std::vector<SType> param_tys;
    param_tys.reserve(call.args.size());
    for (ValueId a : call.args)
      param_tys.push_back(sty_for(a));
    SType ret_ty = call.ty;

    // Override types from the stored Sail wrapper signature for user externs. We know
    // this callee is a user extern (not sailc-compiled) because
    // declare_functions() pre-populated fn_table_ with every Sail
    // function, and we already checked fn_table_ above.
    auto abi_it = cpp_abi_->externs.find(call.callee.id);
    if (abi_it != cpp_abi_->externs.end()) {
      const auto &sail_sig = abi_it->second.sail_sig;
      // Walk the val's non-unit params and override the matching
      // call-site param types. Skip val params classified as Unit
      // (elided by sailc at call sites).
      const auto &val_ptys = sail_sig.param_sir_types;
      const auto &val_kinds = sail_sig.params;
      size_t ci = 0; // call-site param index
      for (size_t vi = 0; vi < val_ptys.size() && ci < param_tys.size(); vi++) {
        if (vi < val_kinds.size() &&
            val_kinds[vi] == CppAbiMetadata::SailCppKind::Unit)
          continue; // elided unit — skip
        param_tys[ci] = val_ptys[vi];
        ci++;
      }
      // Also override the return type.
      ret_ty = sail_sig.ret_sir_type;
      // When the val spec classifies the return as Lbits (polymorphic
      // or wide bitvector), use LBits so the sret mechanism handles
      // it naturally. The caller converts LBits→FBits at the call site.
      if (sail_sig.ret == CppAbiMetadata::SailCppKind::Lbits)
        ret_ty = st(SKind::LBits);
      // Similarly, override parameter types classified as Lbits.
      ci = 0;
      for (size_t vi = 0; vi < val_kinds.size() && ci < param_tys.size(); vi++) {
        if (val_kinds[vi] == CppAbiMetadata::SailCppKind::Unit)
          continue;
        if (val_kinds[vi] == CppAbiMetadata::SailCppKind::Lbits)
          param_tys[ci] = st(SKind::LBits);
        ci++;
      }
    }

    auto *fn = declare_fn(callee, param_tys, ret_ty, /*with_state=*/true,
                          /*c_abi_boundary=*/true);

    auto &abi = cpp_abi_->externs[call.callee.id];
    abi.name_id = call.callee.id;
    if (abi.raw_name.empty())
      abi.raw_name = std::string(interner_.str(call.callee));
    abi.native_symbol = callee;
    abi.native_params = param_tys;
    abi.native_ret = ret_ty;
    abi.native_sret = fn->hasStructRetAttr();
    cpp_abi_->mark_extern_record(ret_ty);
    return fn;
  }

  // Function emission ------------------------------------------------------

  void emit_function(const SFunction &fn) {
    std::string name = zencode(interner_.str(fn.name));
    llvm::Function *F = fn_table_[name];
    if (!F)
      return;
    if (!F->empty())
      return; // already emitted (e.g. duplicate name)

    value_map_.clear();
    sty_.clear();
    vec_spill_slots_.clear();
    // Reserve roughly the function's value-id range so the per-instr
    // bind_value calls amortise to O(1).
    value_map_.reserve(fn.next_value);
    sty_.reserve(fn.next_value);

    // Attach a DISubprogram so per-instruction DILocation nodes (Step 4)
    // have a scope to point at, and so that addr2line / gdb / ASan
    // backtraces resolve this function back to its source file. The
    // declaration line comes from the first SInstr with a valid loc.
    cur_sp_ = make_subprogram(F, fn);

    auto *entry = llvm::BasicBlock::Create(*ctx_, "entry", F);
    llvm::IRBuilder<> b(entry);

    // Bind parameters. The argument order is:
    //   [out_ptr], state_ptr, sir_param_0, sir_param_1, ...
    // out_ptr is present for functions in sret_fns_.
    bool fn_is_sret = sret_fns_.contains(name);
    cur_sret_ptr_ = nullptr;
    cur_state_arg_ = nullptr;
    {
      auto arg_it = F->args().begin();
      auto arg_end = F->args().end();
      if (fn_is_sret && arg_it != arg_end) {
        cur_sret_ptr_ = &*arg_it;
        cur_sret_ptr_->setName("sret");
        ++arg_it;
      }
      if (arg_it != arg_end) {
        cur_state_arg_ = &*arg_it;
        cur_state_arg_->setName("state");
        ++arg_it;
      }
      unsigned i = 0;
      for (; arg_it != arg_end; ++arg_it) {
        ValueId vid = ValueId(i);
        // Coerce to the SIR-declared type if it differs (Unit→i64).
        SType pty = value_sty((i < fn.param_tys.size()) ? fn.param_tys[i]
                                                        : st(SKind::FInt, 64));
        bind_value(vid, &*arg_it, pty);
        i++;
      }
    }

    // Hoist entry-block allocas. Each alloca's loc was stamped at SIR
    // build time (function-scope fallback when no surrounding source
    // expression was active), so the resulting llvm::AllocaInst gets a
    // !dbg pointing inside this function's DISubprogram. Without that
    // the verifier rejects the alloca for "instruction in a debug-info
    // function with no !dbg".
    for (const auto &a : fn.entry_allocas) {
      set_builder_loc(b, a.loc);
      SType aty = value_sty(a.ty);
      llvm::Value *v = b.CreateAlloca(value_llvm_type(aty));
      bind_value(a.result, v, aty);
    }
    // Reset between the alloca pass and the body so the first body
    // instruction doesn't accidentally inherit the last alloca's loc.
    set_builder_loc(b, SourceLoc{});

    // Pre-create LLVM blocks for every Label so forward branches resolve.
    std::unordered_map<i64, llvm::BasicBlock *> blocks;
    for (const auto &ins : fn.instrs) {
      if (ins.k == IKind::Label && !blocks.contains((i64)ins.int_val)) {
        blocks[(i64)ins.int_val] = llvm::BasicBlock::Create(
            *ctx_, "bb" + std::to_string((i64)ins.int_val), F);
      }
    }

    bool block_terminated = false;
    for (const auto &ins : fn.instrs) {
      if (ins.k == IKind::Label) {
        llvm::BasicBlock *target = blocks[(i64)ins.int_val];
        if (!block_terminated &&
            b.GetInsertBlock()->getTerminator() == nullptr) {
          b.CreateBr(target);
        }
        b.SetInsertPoint(target);
        block_terminated = false;
        continue;
      }
      // Always record the type — dead-code instructions still want
      // their result-id sty visible to a later live use that
      // dominates them.
      record_sty(ins.result, ins.ty);
      if (block_terminated)
        continue;
      // Anchor the IRBuilder's debug location to this SInstr's loc so
      // every llvm::Instruction created during emit_instr — including
      // helper-emitted casts / coerces — inherits the right !dbg.
      set_builder_loc(b, ins.loc);
      emit_instr(b, fn, ins, blocks);
      if (ins.k == IKind::Ret || ins.k == IKind::Br || ins.k == IKind::CondBr) {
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
    if (v == kInvalidValue || v >= sty_.size() || sty_[v].k == SKind::Unit)
      return st(SKind::FInt, 64);
    return sty_[v];
  }

  // Recursively coerce an aggregate value to a target struct type by
  // extracting each element, converting it (trunc/zext for integers,
  // recurse for nested structs), and re-inserting. Falls back to undef
  // for element count mismatches or unsupported element types.
  llvm::Value *coerce_aggregate(llvm::IRBuilder<> &b, llvm::Value *v,
                                llvm::Type *dst) {
    if (v->getType() == dst)
      return v;
    if (!dst->isStructTy() || !v->getType()->isStructTy())
      return as_or_undef(v, dst);
    auto *st_src = llvm::cast<llvm::StructType>(v->getType());
    auto *st_dst = llvm::cast<llvm::StructType>(dst);
    if (st_src->getNumElements() != st_dst->getNumElements())
      return as_or_undef(v, dst);
    llvm::Value *result = llvm::UndefValue::get(dst);
    for (unsigned k = 0; k < st_dst->getNumElements(); k++) {
      llvm::Value *elem = b.CreateExtractValue(v, k);
      llvm::Type *dst_elem = st_dst->getElementType(k);
      if (elem->getType() != dst_elem) {
        if (elem->getType()->isIntegerTy() && dst_elem->isIntegerTy()) {
          unsigned sw = elem->getType()->getIntegerBitWidth();
          unsigned dw = dst_elem->getIntegerBitWidth();
          elem = sw > dw ? b.CreateTrunc(elem, dst_elem)
                         : b.CreateZExt(elem, dst_elem);
        } else if (elem->getType()->isStructTy() && dst_elem->isStructTy()) {
          elem = coerce_aggregate(b, elem, dst_elem);
        } else {
          elem = as_or_undef(elem, dst_elem);
        }
      }
      result = b.CreateInsertValue(result, elem, k);
    }
    return result;
  }

  void emit_instr(llvm::IRBuilder<> &b, const SFunction &fn, const SInstr &i,
                  std::unordered_map<i64, llvm::BasicBlock *> &blocks) {
    switch (i.k) {
    case IKind::ConstInt: {
      llvm::Type *ty = value_llvm_type(i.ty);
      unsigned w = ty->isIntegerTy() ? ty->getIntegerBitWidth() : 64;
      if (w <= 64) {
        value_map_[i.result] = llvm::ConstantInt::get(int_ty(w), (u64)i.int_val,
                                                      /*IsSigned=*/true);
      } else {
        // SIR stores scalar literals in i128. When the destination width is
        // wider than 128 bits, preserve the low 128 bits and sign-extend the
        // remaining words so negative bitvector literals like `0xffff...ffff`
        // still materialize as full-width all-ones.
        unsigned n_words = (w + 63) / 64;
        std::vector<u64> words(n_words, i.int_val < 0 ? ~u64(0) : u64(0));
        words[0] = (u64)i.int_val;
        if (n_words > 1)
          words[1] = (u64)((unsigned __int128)i.int_val >> 64);
        value_map_[i.result] = llvm::ConstantInt::get(
            *ctx_, llvm::APInt(w, llvm::ArrayRef<u64>(words)));
      }
      break;
    }
    case IKind::ConstBool: {
      value_map_[i.result] =
          llvm::ConstantInt::get(int_ty(1), i.bool_val ? 1 : 0);
      break;
    }
    case IKind::ConstUnit:
      // Unit has no value-side representation. Anything that looks
      // it up will get a zero-of-expected-type via val_for().
      break;
    case IKind::ConstStr: {
      auto it = str_pool_.find(i.str_val.id);
      if (it == str_pool_.end()) {
        value_map_[i.result] = llvm::ConstantPointerNull::get(ptr_ty());
        break;
      }
      // Pointer to first byte of the global; in opaque-ptr LLVM the
      // global itself already has type ptr.
      value_map_[i.result] = it->second;
      break;
    }
    case IKind::Add:
    case IKind::Sub:
    case IKind::Mul:
    case IKind::And:
    case IKind::Or:
    case IKind::Xor: {
      llvm::Type *ity = int_ty(type_width(i.ty));
      auto [a, c] = load_int_binop_args(b, i, ity);
      value_map_[i.result] = b.CreateBinOp(binop_for_kind(i.k), a, c);
      break;
    }
    case IKind::SDiv:
    case IKind::SRem:
    case IKind::UDiv:
    case IKind::URem: {
      llvm::Type *ity = int_ty(type_width(i.ty));
      auto [a, c] = load_int_binop_args(b, i, ity);
      auto *zero = llvm::ConstantInt::get(ity, 0);
      llvm::Value *divisor_is_zero = b.CreateICmpEQ(c, zero);
      bool rem = i.k == IKind::SRem || i.k == IKind::URem;
      llvm::Value *aneg = nullptr;
      llvm::Value *negative = nullptr;
      auto op = binop_for_kind(i.k);
      if (i.unsigned_args) {
        // Use unsigned magnitudes when just one integer operand retains an
        // unsigned view. Negation has no nsw flag, so abs(INT_MIN) is valid
        // as an unsigned magnitude at the same width.
        aneg = (i.unsigned_args & 1) ? b.getFalse() : b.CreateICmpSLT(a, zero);
        llvm::Value *cneg = (i.unsigned_args & 2)
                                ? b.getFalse() : b.CreateICmpSLT(c, zero);
        a = b.CreateSelect(aneg, b.CreateNeg(a), a);
        c = b.CreateSelect(cneg, b.CreateNeg(c), c);
        negative = rem ? aneg : b.CreateXor(aneg, cneg);
        op = rem ? llvm::Instruction::URem : llvm::Instruction::UDiv;
      }
      if (i.zero_divisor_returns_zero)
        c = b.CreateSelect(divisor_is_zero, llvm::ConstantInt::get(ity, 1), c);
      llvm::Value *result = b.CreateBinOp(op, a, c);
      if (i.euclidean_division && aneg) {
        llvm::Value *r = rem ? result : b.CreateURem(a, c);
        llvm::Value *adjust = b.CreateAnd(aneg, b.CreateICmpNE(r, zero));
        llvm::Value *adjusted = rem
            ? b.CreateSub(c, r)
            : b.CreateAdd(result, llvm::ConstantInt::get(ity, 1));
        result = b.CreateSelect(adjust, adjusted, result);
      }
      if (negative && !(rem && i.euclidean_division))
        result = b.CreateSelect(negative, b.CreateNeg(result), result);
      if (i.zero_divisor_returns_zero)
        result = b.CreateSelect(divisor_is_zero, zero, result);
      value_map_[i.result] = result;
      break;
    }
    case IKind::Shl:
    case IKind::LShr:
    case IKind::AShr: {
      // LLVM's shl/lshr/ashr produce poison when the shift amount is
      // >= the operand width, but Sail defines `x << n` as
      // `x * 2^n mod 2^width` — i.e. 0 for n >= width. Guard with a
      // select so out-of-range shift counts collapse cleanly.
      // AShr still needs to deliver the all-sign-bits limit value.
      u32 w = type_width(i.ty);
      llvm::Type *ity = int_ty(w);
      auto [a, c] = load_int_binop_args(b, i, ity);
      llvm::Value *shifted = b.CreateBinOp(binop_for_kind(i.k), a, c);
      llvm::Value *limit = llvm::ConstantInt::get(ity, w);
      llvm::Value *in_range = b.CreateICmpULT(c, limit);
      llvm::Value *fallback;
      if (i.k == IKind::AShr) {
        fallback = b.CreateAShr(a, llvm::ConstantInt::get(ity, w - 1));
      } else {
        fallback = llvm::ConstantInt::get(ity, 0);
      }
      value_map_[i.result] = b.CreateSelect(in_range, shifted, fallback);
      break;
    }
    case IKind::ICmpEq:
    case IKind::ICmpNe:
    case IKind::ICmpSLt:
    case IKind::ICmpSLe:
    case IKind::ICmpSGt:
    case IKind::ICmpSGe:
    case IKind::ICmpULt:
    case IKind::ICmpULe:
    case IKind::ICmpUGt:
    case IKind::ICmpUGe: {
      u32 wa = type_width(sty_for(i.args[0]));
      u32 wb = type_width(sty_for(i.args[1]));
      llvm::Type *ity = int_ty(std::max(wa, wb));
      auto [a, c] = load_int_binop_args(b, i, ity);
      auto pred = predicate_for_kind(i.k);
      llvm::Value *result;
      if (i.unsigned_args) {
        // A negative signed operand sorts before every unsigned view and
        // cannot be equal to one, even if their i128 bit patterns match.
        bool signed_lhs = !(i.unsigned_args & 1);
        llvm::Value *s = signed_lhs ? a : c;
        auto *zero = llvm::ConstantInt::get(ity, 0);
        llvm::Value *negative = b.CreateICmpSLT(s, zero);
        bool negative_result = pred == llvm::CmpInst::ICMP_NE ||
            (pred != llvm::CmpInst::ICMP_EQ &&
             ((pred == llvm::CmpInst::ICMP_SLT ||
               pred == llvm::CmpInst::ICMP_SLE) == signed_lhs));
        result = b.CreateICmp(llvm::ICmpInst::getUnsignedPredicate(pred), a, c);
        result = b.CreateSelect(negative, b.getInt1(negative_result), result);
      } else {
        result = b.CreateICmp(pred, a, c);
      }
      value_map_[i.result] = result;
      break;
    }
    case IKind::Neg: {
      llvm::Type *ity = value_llvm_type(sty_for(i.args[0]));
      value_map_[i.result] = b.CreateNeg(val_at(b, i.args[0], ity));
      break;
    }
    case IKind::Not: {
      SType ty = sty_for(i.args[0]);
      if (ty.k == SKind::Unit)
        ty = st(SKind::Bool);
      llvm::Type *ity = value_llvm_type(ty);
      value_map_[i.result] = b.CreateNot(val_at(b, i.args[0], ity));
      break;
    }
    case IKind::Call: {
      // Runtime externs (sail_print_int, pow2, ...) are declared
      // under their raw interned name by declare_externs(). Sail
      // functions and user externs use z-encoded names. Check
      // fn_table_ with the raw name first; if it hits, use that.
      std::string raw = std::string(interner_.str(i.callee));
      std::string callee =
          fn_table_.contains(raw) ? raw : zencode(raw);
      llvm::Function *callee_fn = lazy_declare_callee(callee, i);
      llvm::FunctionType *fty = callee_fn->getFunctionType();

      // Sail-to-Sail edges thread the current ModelState* through.
      // Stateless C externs (runtime helpers + user-provided extern
      // val implementations) get the SIR args verbatim.
      bool prepend_state = takes_state_.contains(callee);
      bool callee_sret = sret_fns_.contains(callee);
      unsigned param_offset =
          (callee_sret ? 1 : 0) + (prepend_state ? 1 : 0);

      // For sret/outptr callees, provide a buffer for the return value.
      // Reuse a per-function sret alloca to avoid accumulating hundreds
      // of entry-block allocas in large dispatch functions. The sret
      llvm::AllocaInst *sret_alloca = nullptr;
      if (callee_sret) {
        auto frt = func_return_ty_.find(callee);
        llvm::Type *sret_ty =
            frt != func_return_ty_.end()
                ? llvm_type(frt->second)
                : llvm::StructType::get(*ctx_);
        llvm::IRBuilder<> entry_b(
            &b.GetInsertBlock()->getParent()->getEntryBlock(),
            b.GetInsertBlock()->getParent()->getEntryBlock().begin());
        sret_alloca = entry_b.CreateAlloca(sret_ty);
      }

      std::vector<llvm::Value *> args;
      args.reserve(i.args.size() + param_offset);
      if (callee_sret)
        args.push_back(sret_alloca);
      if (prepend_state)
        args.push_back(cur_state_arg_);
      // Look up the callee's declared SIR param types for FBits->LBits
      // conversion. The func_param_ty_ table has the authoritative types.
      std::vector<SType> *callee_sir_params = nullptr;
      {
        auto fpt = func_param_ty_.find(callee);
        if (fpt != func_param_ty_.end())
          callee_sir_params = &fpt->second;
      }
      for (size_t k = 0; k < i.args.size(); k++) {
        llvm::Type *want;
        size_t fty_idx = k + param_offset;
        if (!fty->isVarArg() && fty_idx < fty->getNumParams()) {
          want = fty->getParamType(fty_idx);
        } else {
          want = value_llvm_type(sty_for(i.args[k]));
          if (want->isIntegerTy(1)) {
            want = int_ty(32);
          }
        }
        // FBits/FInt->LBits conversion: when the callee expects an lbits
        // parameter but we have a fixed-width bitvector or integer,
        // build an lbits struct on the stack and pass it by value.
        // FInt arises when the SIR specializer types a polymorphic
        // bits('n) parameter as int (e.g. error codes passed through
        // push_to_stack → write_mem → __write_mem).
        SType arg_sty = sty_for(i.args[k]);
        bool callee_wants_lbits = callee_sir_params && k < callee_sir_params->size() &&
                                  (*callee_sir_params)[k].k == SKind::LBits;
        if (callee_wants_lbits &&
            (arg_sty.k == SKind::FBits || arg_sty.k == SKind::FInt)) {
          llvm::Value *fbits_val = val_for(i.args[k], value_llvm_type(arg_sty));
          llvm::Value *lbits_ptr = fbits_to_lbits(b, fbits_val, arg_sty.width);
          // Pass lbits by pointer with byval attribute. Large structs
          // on x86-64 are passed by hidden reference; using byval
          // makes this explicit and matches the C ABI.
          args.push_back(lbits_ptr);
        } else {
          args.push_back(val_at(b, i.args[k], want));
        }
      }
      auto *call = b.CreateCall(callee_fn, args);
      // Mirror byval on the call site, not just the callee declaration.
      // Without this, LLVM can treat the passed pointer as an ordinary ptr
      // and optimize away stores that initialize the pointee, even though the
      // ABI-lowered call later copies the aggregate by value.
      {
        unsigned pi = param_offset;
        for (const SType &p : callee_sir_params ? *callee_sir_params
                                                : std::vector<SType>{}) {
          if (p.k == SKind::LBits) {
            call->addParamAttr(
                pi, llvm::Attribute::getWithByValType(*ctx_,
                                                      lbits_llvm_type()));
          }
          pi++;
        }
      }
      llvm::Value *r = call;
      if (callee_sret) {
        // Load the result from the sret buffer.
        auto frt = func_return_ty_.find(callee);
        SType callee_ret_sty = frt != func_return_ty_.end()
                                   ? frt->second
                                   : st(SKind::Unit);
        llvm::Type *sret_ty = frt != func_return_ty_.end()
                                  ? llvm_type(frt->second)
                                  : llvm::StructType::get(*ctx_);
        // LBits->FBits conversion: when the callee returns an lbits
        // struct but the call site expects a fixed-width bitvector,
        // extract the bits from the lbits struct.
        if (callee_ret_sty.k == SKind::LBits &&
            i.ty.k == SKind::FBits) {
          value_map_[i.result] =
              lbits_to_fbits(b, sret_alloca, i.ty.width);
          sty_[i.result] = i.ty;
        } else {
          value_map_[i.result] = b.CreateLoad(sret_ty, sret_alloca);
          if (frt != func_return_ty_.end())
            sty_[i.result] = frt->second;
        }
      } else if (!fty->getReturnType()->isVoidTy()) {
        value_map_[i.result] = r;
        auto frt = func_return_ty_.find(callee);
        if (frt != func_return_ty_.end())
          sty_[i.result] = frt->second;
      }
      break;
    }
    case IKind::Ret: {
      // sret: store through the output pointer and return void.
      if (cur_sret_ptr_) {
        llvm::Type *sret_ty = llvm_type(fn.return_ty);
        if (!i.args.empty()) {
          llvm::Value *v = val_for(i.args[0], sret_ty);
          v = coerce_aggregate(b, v, sret_ty);
          b.CreateStore(v, cur_sret_ptr_);
        }
        b.CreateRetVoid();
        break;
      }
      if (fn.return_ty.k == SKind::Unit) {
        b.CreateRetVoid();
        break;
      }
      llvm::Type *rt = llvm_type(fn.return_ty);
      if (i.args.empty()) {
        b.CreateRet(llvm::Constant::getNullValue(rt));
        break;
      }
      llvm::Value *v = val_for(i.args[0], rt);
      if (rt->isStructTy() || rt->isArrayTy()) {
        b.CreateRet(coerce_aggregate(b, v, rt));
      } else if (rt->isPointerTy()) {
        b.CreateRet(v->getType()->isPointerTy()
                        ? v
                        : llvm::ConstantPointerNull::get(
                              llvm::cast<llvm::PointerType>(rt)));
      } else {
        b.CreateRet(coerce_to(b, v, rt));
      }
      break;
    }
    case IKind::ZExt:
    case IKind::SExt:
    case IKind::Trunc: {
      SType src_ty = value_sty(sty_for(i.args[0]));
      SType dst_ty = value_sty(i.ty);
      u32 sw = type_width(src_ty);
      u32 dw = type_width(dst_ty);
      llvm::Type *dt = value_llvm_type(dst_ty);
      if (sw == 0 || dw == 0) {
        value_map_[i.result] = llvm::Constant::getNullValue(dt);
        break;
      }
      // When the actual LLVM value is wider than the SIR type says
      // (from a widened i128 Mul whose SIR type is still b64/i64),
      // use the raw value to avoid truncating the high bits. This
      // lets `to_bits(128, product)` see the full 128-bit product.
      // Skip for SExt: coerce_to uses ZExt, which is wrong for
      // sign extension (e.g. sign_extend(bits(1)) stored as i8
      // must sext from 1 bit, not zext from 8 bits).
      if (i.k != IKind::SExt) {
        llvm::Value *raw = val_for(i.args[0], nullptr);
        if (raw && raw->getType()->isIntegerTy() && dt->isIntegerTy() &&
            raw->getType()->getIntegerBitWidth() > sw &&
            dt->getIntegerBitWidth() >= raw->getType()->getIntegerBitWidth()) {
          value_map_[i.result] = coerce_to(b, raw, dt);
          break;
        }
      }
      llvm::Type *srct = value_llvm_type(src_ty);
      llvm::Value *v = nullptr;
      if (i.k == IKind::SExt) {
        llvm::Value *raw = val_for(i.args[0], srct);
        if (raw && raw->getType()->isIntegerTy() && srct->isIntegerTy()) {
          unsigned hw = raw->getType()->getIntegerBitWidth();
          unsigned swt = srct->getIntegerBitWidth();
          if (hw == swt)
            v = raw;
          else if (hw > swt)
            v = b.CreateTrunc(raw, srct);
          else
            v = b.CreateZExt(raw, srct);
        } else {
          v = coerce_to(b, raw, srct);
        }
      } else {
        v = val_at(b, i.args[0], srct);
      }
      if (sw == dw)
        value_map_[i.result] = v;
      else if (sw > dw)
        value_map_[i.result] = b.CreateTrunc(v, dt);
      else if (i.k == IKind::SExt)
        value_map_[i.result] = b.CreateSExt(v, dt);
      else
        value_map_[i.result] = b.CreateZExt(v, dt);
      break;
    }
    case IKind::Alloca:
      // Already hoisted in emit_function().
      break;
    case IKind::Store: {
      // args[0] = ptr, args[1] = val.
      SType vty = sty_for(i.args[1]);
      if (vty.k == SKind::Unit)
        vty = i.ty;
      vty = value_sty(vty);
      llvm::Type *vt = value_llvm_type(vty);
      llvm::Value *val = val_for(i.args[1], vt);
      if (is_int_like(vty.k))
        val = coerce_to(b, val, vt);
      llvm::Value *ptr = val_for(i.args[0], ptr_ty());
      b.CreateStore(val, ptr);
      break;
    }
    case IKind::Load: {
      SType lty = value_sty(i.ty);
      sty_[i.result] = lty;
      llvm::Type *lt = value_llvm_type(lty);
      llvm::Value *ptr = val_for(i.args[0], ptr_ty());
      value_map_[i.result] = b.CreateLoad(lt, ptr);
      break;
    }
    case IKind::Br: {
      auto it = blocks.find((i64)i.int_val);
      if (it != blocks.end())
        b.CreateBr(it->second);
      break;
    }
    case IKind::CondBr: {
      auto t = blocks.find((i64)i.int_val);
      auto f = blocks.find((i64)i.int_val2);
      if (t == blocks.end() || f == blocks.end())
        break;
      llvm::Value *cond = val_for(i.args[0], int_ty(1));
      cond = coerce_to(b, cond, int_ty(1));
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
      value_map_[i.result] = insert_into_aggregate(
          b, st_ty, i.args, st_ty->getNumElements(),
          [&](unsigned k) { return st_ty->getElementType(k); });
      break;
    }
    case IKind::TupleField: {
      SType src_ty = sty_for(i.args[0]);
      if (src_ty.k != SKind::Tuple) {
        llvm::Type *ft = value_llvm_type(i.ty);
        value_map_[i.result] = llvm::Constant::getNullValue(ft);
        break;
      }
      llvm::Type *st_ty = llvm_type(src_ty);
      llvm::Value *src = as_or_undef(val_for(i.args[0], st_ty), st_ty);
      value_map_[i.result] = b.CreateExtractValue(src, (unsigned)i.int_val);
      break;
    }
    case IKind::RegLoad: {
      // Look up this register's slot in the ModelState struct and
      // load through the per-instance state pointer that the function
      // received as its first arg. The pre-state-pointer codegen used
      // a module-level global per register; that broke multi-instance
      // and is gone.
      auto rit = reg_field_idx_.find(i.str_val.id);
      if (rit == reg_field_idx_.end() || !cur_state_arg_) {
        llvm::Type *lt = value_llvm_type(i.ty);
        value_map_[i.result] = llvm::Constant::getNullValue(lt);
        break;
      }
      unsigned idx = rit->second;
      llvm::Type *fty = state_struct_ty_->getElementType(idx);
      llvm::Value *gep =
          b.CreateStructGEP(state_struct_ty_, cur_state_arg_, idx);
      llvm::Type *lt = value_llvm_type(i.ty);
      llvm::Value *loaded = b.CreateLoad(fty, gep);
      // Coerce the field's storage type back to the SIR-declared type
      // if they differ (e.g. Bool stored as i8 but consumed as i1).
      if (loaded->getType() != lt)
        loaded = coerce_to(b, loaded, lt);
      value_map_[i.result] = loaded;
      break;
    }
    case IKind::RegStore: {
      auto rit = reg_field_idx_.find(i.str_val.id);
      if (rit == reg_field_idx_.end() || !cur_state_arg_)
        break;
      unsigned idx = rit->second;
      llvm::Type *vt = state_struct_ty_->getElementType(idx);
      llvm::Value *gep =
          b.CreateStructGEP(state_struct_ty_, cur_state_arg_, idx);
      llvm::Value *val = val_for(i.args[0], vt);
      if (vt->isIntegerTy())
        val = coerce_to(b, val, vt);
      b.CreateStore(val, gep);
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
      value_map_[i.result] =
          insert_into_aggregate(b, arr_ty, i.args, arr_ty->getNumElements(),
                                [&](unsigned) { return et; });
      break;
    }
    case IKind::ListCons:
    case IKind::ListHead: {
      // Pass a copy through an entry-block slot. Elements can be wider
      // than a Sail int, including structs with target-dependent padding.
      bool cons = i.k == IKind::ListCons;
      llvm::Type *ty = value_llvm_type(cons ? i.ty.elems[0] : i.ty);
      llvm::IRBuilder<> entry_b(
          &b.GetInsertBlock()->getParent()->getEntryBlock(),
          b.GetInsertBlock()->getParent()->getEntryBlock().begin());
      auto *slot = entry_b.CreateAlloca(ty);
      auto size = mod_->getDataLayout().getTypeAllocSize(ty).getFixedValue();
      auto *list = val_at(b, i.args.back(), ptr_ty());
      if (cons) {
        // Zero padding so list equality sees deterministic bytes.
        b.CreateMemSet(slot, b.getInt8(0), size, slot->getAlign());
        b.CreateStore(val_at(b, i.args[0], ty), slot);
        value_map_[i.result] = b.CreateCall(fn_table_.at("sail_list_cons"),
                                            {slot, b.getInt64(size), list});
      } else {
        b.CreateCall(fn_table_.at("sail_list_head"), {slot, b.getInt64(size), list});
        value_map_[i.result] = b.CreateLoad(ty, slot);
      }
      break;
    }
    case IKind::VecAccess: {
      SType vec_ty = sty_for(i.args[0]);
      llvm::Type *elem_llvm = value_llvm_type(i.ty);
      auto [_, gep] = vec_elem_slot(b, vec_ty, i.args[0], i.args[1]);
      value_map_[i.result] = b.CreateLoad(elem_llvm, gep);
      break;
    }
    case IKind::VecUpdate: {
      SType vec_ty = sty_for(i.args[0]);
      SType elem_ty = (vec_ty.elems && vec_ty.n_elems > 0)
                          ? vec_ty.elems[0]
                          : st(SKind::FInt, 64);
      llvm::Type *vec_llvm = llvm_type(vec_ty);
      llvm::Type *elem_llvm = value_llvm_type(elem_ty);
      auto [slot, gep] = vec_elem_slot(b, vec_ty, i.args[0], i.args[1]);
      llvm::Value *new_val =
          coerce_field(b, val_for(i.args[2], elem_llvm), elem_llvm);
      b.CreateStore(new_val, gep);
      value_map_[i.result] = b.CreateLoad(vec_llvm, slot);
      break;
    }
    case IKind::UnionMake: {
      // Build a value of `{i64 tag, [N x i8]}` for the requested
      // variant. The payload is constructed as the variant's own
      // struct type, then stored through a pointer bitcast onto the
      // union's payload buffer so the bytes are laid out exactly
      // where the matching UnionGetField will read them.
      SType union_ty = i.ty;
      llvm::StructType *storage = union_storage_type(union_ty.struct_name_id);
      llvm::Value *slot = b.CreateAlloca(storage);
      llvm::Type *i64 = int_ty(64);
      // Store the tag at field 0.
      llvm::Value *tag_ptr = b.CreateStructGEP(storage, slot, 0);
      b.CreateStore(llvm::ConstantInt::get(i64, (u64)i.int_val), tag_ptr);
      // Build the variant's payload struct value (or skip if it's a
      // nullary variant).
      const std::vector<SType> *variant_fields =
          lookup_variant_fields(union_ty.struct_name_id, i.int_val);
      if (variant_fields && !variant_fields->empty()) {
        llvm::StructType *vt = variant_payload_type(*variant_fields);
        // Aggregate field type mismatch falls back to a null of the
        // field type so insertvalue stays well-typed. Real mismatches
        // here would indicate a sir_build/codegen disagreement about
        // variant layout and would surface as test failures.
        llvm::Value *agg = insert_into_aggregate(
            b, vt, i.args, vt->getNumElements(),
            [&](unsigned k) { return vt->getElementType(k); });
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
      llvm::Value *uv = load_union_value(i.args[0]).second;
      value_map_[i.result] = b.CreateExtractValue(uv, 0);
      break;
    }
    case IKind::UnionGetField: {
      auto [storage, uv] = load_union_value(i.args[0]);
      // Materialise the union value into stack memory so we can take
      // a pointer to its payload buffer and reload through the
      // variant's struct type.
      llvm::Value *slot = b.CreateAlloca(storage);
      b.CreateStore(uv, slot);
      const std::vector<SType> *variant_fields =
          lookup_variant_fields(sty_for(i.args[0]).struct_name_id, i.int_val);
      llvm::Type *result_ty = value_llvm_type(i.ty);
      if (!variant_fields || size_t(i.int_val2) >= variant_fields->size()) {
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
      value_map_[i.result] = b.CreateExtractValue(full, (unsigned)i.int_val2);
      break;
    }
    }
  }
};

} // namespace

EmittedModule emit_llvm(SModule &module, Interner &interner,
                        const SourceManager &sm, CppAbiMetadata *cpp_abi,
                        bool emit_cpp) {
  Lowerer l(module, interner, sm, cpp_abi);
  return l.run(emit_cpp);
}

} // namespace sail
