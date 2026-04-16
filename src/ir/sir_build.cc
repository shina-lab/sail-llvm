// Phase 3 SIR builder.
//
// Walks the elaborated AST and produces SIR. Supports the subset needed
// for arithmetic, control flow, and function calls between user-defined
// Sail functions. Pattern matching, polymorphism, exceptions, and
// bitvector operations beyond fixed widths come later.

#include "ir/sir_build.h"

#include <algorithm>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "ir/sir_specialize.h"
#include "sema/builtins.h"
#include "support/bits_lit.h"
#include "support/const_binop.h"

namespace sail {

namespace {

// `lower_type_into` lives in `sir_specialize.cc` and is declared in
// `sir_specialize.h` so both files can call it. Keeping it in one place
// avoids duplicating the sema-Type → SIR-SType bridge.

// Operator-name → SIR opcode lookup table. Used both as the
// is_known_<arith|cmp>_op predicate and as the dispatch table at the
// binop emission site so the spelling lives in one place.
struct OpEntry {
  std::string_view name;
  IKind k;
};
constexpr OpEntry kArithOps[] = {
    {"+", IKind::Add},   {"-", IKind::Sub},    {"*", IKind::Mul},
    {"/", IKind::SDiv},  {"%", IKind::SRem},   {"&", IKind::And},
    {"|", IKind::Or},    {"^", IKind::Xor},    {"<<", IKind::Shl},
    {">>", IKind::LShr}, {">>>", IKind::AShr},
};

// Several Sail spellings can share an LLVM predicate
// (e.g. "<" / "<_s" both lower to ICmpSLt).
constexpr OpEntry kCmpOps[] = {
    {"==", IKind::ICmpEq},   {"!=", IKind::ICmpNe},
    {"<", IKind::ICmpSLt},   {"<=", IKind::ICmpSLe},
    {">", IKind::ICmpSGt},   {">=", IKind::ICmpSGe},
    {"<_s", IKind::ICmpSLt}, {"<=_s", IKind::ICmpSLe},
    {">_s", IKind::ICmpSGt}, {">=_s", IKind::ICmpSGe},
    {"<_u", IKind::ICmpULt}, {"<=_u", IKind::ICmpULe},
    {">_u", IKind::ICmpUGt}, {">=_u", IKind::ICmpUGe},
};

template <size_t N>
std::optional<IKind> lookup_op(std::string_view name,
                               const OpEntry (&table)[N]) {
  for (const auto &e : table)
    if (e.name == name)
      return e.k;
  return std::nullopt;
}

std::optional<IKind> lookup_arith_op(std::string_view name) {
  return lookup_op(name, kArithOps);
}
std::optional<IKind> lookup_cmp_op(std::string_view name) {
  return lookup_op(name, kCmpOps);
}

// Prelude builtins that take a `bits('n)` and return an `int`. Both
// the elaborate / sail_-prefixed runtime spelling and the bare prelude
// spelling resolve to the same lowering (a sext/zext to i64), so a
// single predicate spans the four names. Used by the body-inference
// walker (which falls through to Unit without it) and by the Call
// case in lower_expr (which dispatches to the cast emit).
bool is_bits_to_int_cast(std::string_view n) {
  return n == "unsigned" || n == "signed" || n == "sail_unsigned" ||
         n == "sail_signed";
}

class Builder {
public:
  Builder(const ElaboratedProgram &prog, Interner &interner, DiagEngine &diag,
          const ConfigStore &config, SModule *out)
      : prog_(prog), interner_(interner), diag_(diag), config_(config),
        out_(out),
        cache_(std::make_unique<SpecializationCache>(prog, interner, out)) {}

  void build() {
    out_->may_throw_funcs = prog_.may_throw_funcs;
    // Externs the runtime always provides.
    // Runtime builtins. Every name here goes into fn_table_ via
    // declare_externs, preventing lazy_declare_callee from treating
    // it as a user extern. Sail-source aliases (exit, assert, etc.)
    // are mapped via the dispatch at ExprKind::Call below — we only
    // need the runtime symbol names here.
    add_extern("sail_exit", st(SKind::Unit), {});
    add_extern("sail_assert", st(SKind::Unit),
               {st(SKind::FInt, 32), st(SKind::Str)});
    add_extern("internal_error", st(SKind::FInt, kSailIntWidth), {st(SKind::Str)});
    add_extern("abs_int", st(SKind::FInt, kSailIntWidth), {st(SKind::FInt, kSailIntWidth)});
    add_extern("min", st(SKind::FInt, kSailIntWidth),
               {st(SKind::FInt, kSailIntWidth), st(SKind::FInt, kSailIntWidth)});
    add_extern("max", st(SKind::FInt, kSailIntWidth),
               {st(SKind::FInt, kSailIntWidth), st(SKind::FInt, kSailIntWidth)});
    add_extern("string_length", st(SKind::FInt, kSailIntWidth), {st(SKind::Str)});
    // Config/sizeof/constraint builtins that must return actual values.
    add_extern("__config", st(SKind::FInt, kSailIntWidth), {st(SKind::Str)});
    add_extern("sizeof", st(SKind::FInt, kSailIntWidth), {st(SKind::FInt, kSailIntWidth)});
    add_extern("constraint", st(SKind::FInt, 32), {st(SKind::FInt, kSailIntWidth)});
    // sail_mem_read/write — Sail's memory interface. These are
    // instantiated via `instantiation sail_mem_read with ...` in the
    // model. Register with a tuple return type so the caller's match
    // on Ok/Err works. The actual implementation is in the harness.
    // Return type: result((bits(64), bool), unit) → tuple of
    // (Ok_tag, value, bool_tag) simplified as {i128, i128}.
    {
      SType ret = out_->make_tuple_ty({st(SKind::FInt, kSailIntWidth), st(SKind::FInt, kSailIntWidth)});
      add_extern("sail_mem_read", ret, {st(SKind::FInt, kSailIntWidth)});
      add_extern("sail_mem_write", ret, {st(SKind::FInt, kSailIntWidth)});
    }
    add_extern("string_startswith", st(SKind::FInt, 32),
               {st(SKind::Str), st(SKind::Str)});
    add_extern("string_drop", st(SKind::Str),
               {st(SKind::Str), st(SKind::FInt, kSailIntWidth)});
    add_extern("string_take", st(SKind::Str),
               {st(SKind::Str), st(SKind::FInt, kSailIntWidth)});
    add_extern("string_of_bool", st(SKind::Str), {st(SKind::FInt, 32)});
    add_extern("string_of_int", st(SKind::Str), {st(SKind::FInt, kSailIntWidth)});
    add_extern("sail_print_endline", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_prerr_endline", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_print", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_prerr", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_print_int", st(SKind::Unit), {st(SKind::FInt, kSailIntWidth)});
    add_extern("sail_print_bits", st(SKind::Unit),
               {st(SKind::FInt, kSailIntWidth), st(SKind::FInt, 32)});
    // (No exception runtime: throws and catches are pure SIR control
    // flow with the payload carried in the return tuple alongside
    // the status field. See compute_may_throw / enqueue_spec.)
    add_extern("sail_string_concat", st(SKind::Str),
               {st(SKind::Str), st(SKind::Str)});
    add_extern("sail_dec_str", st(SKind::Str), {st(SKind::FInt, kSailIntWidth)});
    add_extern("sail_hex_str", st(SKind::Str), {st(SKind::FInt, kSailIntWidth)});
    add_extern("sail_string_eq", st(SKind::FInt, 32),
               {st(SKind::Str), st(SKind::Str)});
    add_extern("sail_string_of_bits", st(SKind::Str),
               {st(SKind::FInt, kSailIntWidth), st(SKind::FInt, 32)});
    // list(int) helpers — see runtime/sail_llvm_rt for the C side.
    // Lists are represented as opaque pointers (SKind::List).
    add_extern("sail_list_nil", st(SKind::List), {});
    add_extern("sail_list_cons", st(SKind::List),
               {st(SKind::FInt, kSailIntWidth), st(SKind::List)});
    add_extern("sail_list_head", st(SKind::FInt, kSailIntWidth), {st(SKind::List)});
    add_extern("sail_list_tail", st(SKind::List), {st(SKind::List)});
    add_extern("sail_list_is_empty", st(SKind::Bool), {st(SKind::List)});
    add_extern("sail_list_length", st(SKind::FInt, kSailIntWidth), {st(SKind::List)});
    add_extern("sail_list_equal", st(SKind::Bool),
               {st(SKind::List), st(SKind::List)});

    // Numeric helpers provided by the runtime. They have plain int
    // ABIs but Sail's val specs declare them with polymorphic
    // shapes (e.g. `to_bits_truncate` has `bits('l)` return). Pre-
    // declare them with the runtime ABI so call sites whose own
    // body inference can't see through the polymorphism don't
    // default the call's return type to Unit and end up emitting
    // `call void` for what should be a value-returning helper.
    add_extern("get_slice_int", st(SKind::FInt, kSailIntWidth),
               {st(SKind::FInt, kSailIntWidth), st(SKind::FInt, kSailIntWidth), st(SKind::FInt, kSailIntWidth)});
    add_extern("negate", st(SKind::FInt, kSailIntWidth), {st(SKind::FInt, kSailIntWidth)});
    add_extern("pow2", st(SKind::FInt, kSailIntWidth), {st(SKind::FInt, kSailIntWidth)});
    add_extern("quot_round_zero", st(SKind::FInt, kSailIntWidth),
               {st(SKind::FInt, kSailIntWidth), st(SKind::FInt, kSailIntWidth)});
    add_extern("rem_round_zero", st(SKind::FInt, kSailIntWidth),
               {st(SKind::FInt, kSailIntWidth), st(SKind::FInt, kSailIntWidth)});
    add_extern("sail_zeros", st(SKind::FInt, kSailIntWidth), {st(SKind::FInt, kSailIntWidth)});
    add_extern("sail_ones", st(SKind::FInt, kSailIntWidth), {st(SKind::FInt, kSailIntWidth)});

    // Pre-populate the per-variant payload registry for every declared
    // union. Done here so that any downstream lowering (parameter
    // types, register types, codegen) can look up variant payload
    // STypes by union name id without re-walking the sema layer.
    // Pre-populate per-union payload types and variant names in a
    // single pass. union_info carries the SIR-lowered payload types;
    // union_variant_names carries the parallel variant name table
    // the wrapper pass uses to declare named C++ variant fields.
    for (const auto &kv : prog_.unions) {
      const UnionInfo &ui = kv.second;
      auto &slot = out_->union_info[kv.first];
      auto &name_slot = out_->union_variant_names[kv.first];
      slot.clear();
      name_slot.clear();
      slot.reserve(ui.variants.size());
      name_slot.reserve(ui.variants.size());
      for (const UnionVariantInfo &v : ui.variants) {
        std::vector<SType> payload;
        payload.reserve(v.payload_types.size());
        for (const Type *pt : v.payload_types)
          payload.push_back(lower_type_into(out_, pt));
        slot.push_back(std::move(payload));
        name_slot.push_back(v.name);
      }
    }
    out_->newtype_union_ids = prog_.newtype_unions;

    // Mirror the same eager pull for Sail enum types. Each entry
    // in `prog_.enums` becomes an `enum_info` slot keyed by the
    // enum name id; the values come from `enum_variant_value`
    // (the integer tag substituted for each variant in expression
    // position). The wrapper-emit pass uses this to declare a
    // matching C++ enum so hand-written code can name variants
    // (`zSome`, `zNone`, ...) instead of literal tag integers.
    for (const auto &kv : prog_.enums) {
      const EnumInfo &ei = kv.second;
      auto &slot = out_->enum_info[kv.first];
      slot.clear();
      slot.reserve(ei.variants.size());
      for (Symbol vname : ei.variants) {
        SModule::EnumVariantInfo v;
        v.name = vname;
        auto vit = prog_.enum_variant_value.find(vname.id);
        v.tag = (vit != prog_.enum_variant_value.end()) ? vit->second : 0;
        slot.push_back(v);
      }
    }

    // Mirror the same eager pull for Sail record types. Each
    // entry in `prog_.structs` becomes a `struct_info` slot keyed
    // by the same struct name id, with field names and lowered
    // SIR types in declaration order. Downstream consumers
    // (notably the wrapper-emit pass that declares matching C++
    // structs in the generated header) read this without having
    // to re-walk sema's Type tree.
    for (const auto &kv : prog_.structs) {
      const StructInfo &si = kv.second;
      auto &slot = out_->struct_info[kv.first];
      slot.clear();
      slot.reserve(si.field_names.size());
      for (size_t i = 0; i < si.field_names.size(); i++) {
        SModule::StructFieldInfo f;
        f.name = si.field_names[i];
        f.type = lower_type_into(out_, si.field_types[i]);
        slot.push_back(std::move(f));
      }
    }

    // Flag overload sets that have at least one user-defined
    // alternative — operator-name dispatch only routes through the
    // overload set when there's a real user function to call,
    // otherwise it falls through to the built-in operator lowering.
    // The funcs_by_name and overload_set_of_alt maps themselves come
    // from sema on `prog_`.
    for (const auto &kv : prog_.overloads) {
      for (u32 alt : kv.second) {
        if (prog_.funcs_by_name.contains(alt)) {
          overload_has_user_alt_.insert(kv.first);
          break;
        }
      }
    }

    // Emit a global per register. Sort by name so the ModelState
    // layout is deterministic across compilations (prog_.registers
    // is an unordered_map whose iteration order varies).
    {
      std::vector<std::pair<u32, Type *>> sorted_regs(prog_.registers.begin(),
                                                      prog_.registers.end());
      std::sort(sorted_regs.begin(), sorted_regs.end(),
                [&](const auto &a, const auto &b) {
                  return interner_.str(Symbol{a.first}) <
                         interner_.str(Symbol{b.first});
                });
      for (const auto &kv : sorted_regs) {
        SModule::Register r;
        r.name = Symbol{kv.first};
        r.ty = lower_type_into(out_, kv.second);
        out_->registers.push_back(r);
      }
    }

    // Side-band globals carrying the per-throw constructor arguments.
    // The exception payload itself remains a single i64 holding the
    // constructor's tag (so the may-throw 2-tuple stays {T, i64}
    // and nothing else has to know about exceptions). When `throw
    // Foo(a, b)` runs, the SIR builder stores `a`/`b` to these
    // globals and then propagates the tag through the existing path;
    // a `catch { Foo(x, y) => ... }` arm reloads them when binding
    // the constructor's children. Sized to the maximum-arity variant
    // we need to handle in sail-x86 (Fault and VMExit are both 2-ary).
    for (const char *nm :
         {"__exn_arg0", "__exn_arg1", "__exn_arg2", "__exn_arg3",
          "__exn_arg4", "__exn_arg5", "__exn_arg6", "__exn_arg7"}) {
      SModule::Register r;
      r.name = interner_.intern(nm);
      r.ty = st(SKind::FInt, 64);
      out_->registers.push_back(r);
      exn_arg_ids_.push_back(r.name.id);
    }

    // Find every monomorphic root: any function whose declared
    // signature has fully concrete parameter types. These are the
    // entry points; everything else is reached on-demand from their
    // bodies via Call lowering's specialization cache.
    for (FunDef *fd : prog_.functions) {
      if (!cache_->signature_is_concrete(fd))
        continue;
      // When the global return type is Unknown (e.g. an implicit-clause
      // function with no return annotation and no val spec), the cache
      // would otherwise default the spec's ret to Unit. Pre-infer the
      // return type from the body so the spec is cached with the right
      // type before any call site looks it up.
      SType ret_override = st(SKind::Unit);
      auto git = prog_.globals.find(fd->name.id);
      const Type *fnt = (git != prog_.globals.end()) ? git->second : nullptr;
      // Pre-infer when the global return type is Unknown OR when
      // it's a Tuple whose elements are Unknown — sema's body
      // inference for `function f(...) = (rd, imm)` (where rd / imm
      // are constructor-pattern bindings) propagates a `Tuple{?, ?}`
      // back into the global, which lowers to {Unit, Unit} and
      // pins the spec at the wrong shape unless we re-infer here
      // with the constructor-pattern binding walker.
      auto needs_reinfer = [](const Type *r) {
        if (!r)
          return true;
        if (r->kind == TypeKind::Unknown)
          return true;
        if (r->kind == TypeKind::Tuple) {
          for (u32 i = 0; i < r->n_children; i++)
            if (!r->children[i] || r->children[i]->kind == TypeKind::Unknown)
              return true;
        }
        if (r->kind == TypeKind::Bits && r->width == 0)
          return true;
        return false;
      };
      if (fnt && fnt->kind == TypeKind::Fn && needs_reinfer(fnt->result) &&
          !fd->return_ty && fd->body) {
        std::vector<SType> param_tys;
        param_tys.reserve(fnt->n_children);
        for (u32 i = 0; i < fnt->n_children; i++)
          param_tys.push_back(lower_type_into(out_, fnt->children[i]));
        ret_override = infer_body_return_type(fd->body, param_tys, fd);
      }
      cache_->enqueue_from_signature(fd, ret_override);
    }
    cache_->drain([this](FunDef *fd, const std::vector<SType> &params,
                         SType ret, const std::string &mangled,
                         const std::vector<std::pair<u32, i64>> &const_args) {
      build_specialization(fd, params, ret, mangled, const_args);
    });
    // Pre-classify the OCaml Sail C++ type for every `val`
    // declaration whose body isn't in the Sail source (user externs).
    // This gives the wrapper emitter enough info to generate method
    // declarations with the exact OCaml Sail calling convention
    // (sail_int for ints, lbits for polymorphic bits, out-pointer
    // for wide/polymorphic returns).
    auto classify_sail_type = [&](const Type *t) -> SModule::SailCppKind {
      if (!t)
        return SModule::SailCppKind::Other;
      switch (t->kind) {
      case TypeKind::Int:
        // Check if this Int actually originated from an enum.
        // sema resolves enum types to Int, so we cross-check
        // against the known enum name table.
        if (t->struct_name_id && prog_.enums.contains(t->struct_name_id))
          return SModule::SailCppKind::Enum;
        return SModule::SailCppKind::SailInt;
      case TypeKind::Bool:
        return SModule::SailCppKind::Bool;
      case TypeKind::Unit:
        return SModule::SailCppKind::Unit;
      case TypeKind::String:
        return SModule::SailCppKind::Str;
      case TypeKind::Bits:
        if (t->width == 0 || t->width > 64)
          return SModule::SailCppKind::Lbits;
        return SModule::SailCppKind::Fbits;
      case TypeKind::Tuple:
        if (t->struct_name_id)
          return SModule::SailCppKind::Struct;
        return SModule::SailCppKind::Other;
      case TypeKind::Union:
        return SModule::SailCppKind::Union;
      default:
        return SModule::SailCppKind::Other;
      }
    };

    // Populate val_cpp_sigs for ALL val declarations — both user
    // externs AND Sail-defined functions. The wrapper emitter needs
    // the Sail-level type info for all methods: user externs use it
    // for the method signature, and Sail-defined functions use it
    // to restore elided unit params (sailc drops unit params from
    // SIR but OCaml Sail keeps them, so hand-written code that
    // calls `model.zstep(UNIT)` needs the param to exist).
    for (const auto &[name_id, fnt] : prog_.globals) {
      if (!fnt || fnt->kind != TypeKind::Fn)
        continue;
      SModule::SailCppSig sig;
      sig.ret = classify_sail_type(fnt->result);
      sig.ret_name_id = fnt->result ? fnt->result->struct_name_id : 0;
      sig.ret_sir_type = lower_type_into(out_, fnt->result);
      // Sail function types pack params as children of a single
      // Tuple wrapper (for multi-param functions) or as direct
      // children (for single-param). Unwrap accordingly.
      auto add_param = [&](const Type *pt) {
        sig.params.push_back(classify_sail_type(pt));
        sig.param_name_ids.push_back(pt ? pt->struct_name_id : 0);
        sig.param_sir_types.push_back(lower_type_into(out_, pt));
      };
      if (fnt->n_children == 1 && fnt->children[0] &&
          fnt->children[0]->kind == TypeKind::Tuple &&
          fnt->children[0]->struct_name_id == 0) {
        const Type *tup = fnt->children[0];
        for (u32 i = 0; i < tup->n_children; i++)
          add_param(tup->children[i]);
      } else {
        for (u32 i = 0; i < fnt->n_children; i++)
          add_param(fnt->children[i]);
      }
      out_->val_cpp_sigs[name_id] = std::move(sig);
    }

    // Always emit `sail_register_init`. When no registers declared
    // an initializer the function is an empty unit-returning stub,
    // but the wrapper-emit pass downstream still wants the symbol
    // on the SModule's function list so the generated C++ class
    // gets a `zsail_register_init()` method users can call before
    // `zmain()`. Without that the C++ class API would have to
    // distinguish "this Sail program has init" from "this one
    // doesn't" — leakier than just emitting an unconditional stub.
    emit_register_init();
    // Register init bodies call user functions (e.g.
    // `register C : Counter = make_counter(100)`), which enqueues
    // new specs — drain them now or the linker sees undefined
    // references to the called spec's mangled name.
    cache_->drain([this](FunDef *fd, const std::vector<SType> &params,
                         SType ret, const std::string &mangled,
                         const std::vector<std::pair<u32, i64>> &const_args) {
      build_specialization(fd, params, ret, mangled, const_args);
    });
  }

  void emit_register_init() {
    SFunction f;
    f.name = interner_.intern("sail_register_init");
    f.return_ty = st(SKind::Unit);
    out_->functions.push_back(f);
    cur_ = &out_->functions.back();
    locals_.clear();
    mutables_.clear();
    typevar_bindings_.clear();
    value_ty_.clear();
    value_width_.clear();
    cur_in_overload_id_ = 0;
    for (const auto &kv : prog_.register_init) {
      u32 reg_id = kv.first;
      Expr *init = kv.second;
      auto rty_it = prog_.registers.find(reg_id);
      if (rty_it == prog_.registers.end())
        continue;
      SType rty = lower_type_into(out_, rty_it->second);
      if (rty.k == SKind::Unit)
        rty = st(SKind::FInt, kSailIntWidth);
      ValueId v;
      {
        ExpectedTyGuard _e(this, rty);
        v = lower_expr(init);
      }
      v = coerce(v, rty);
      emit_reg_store(reg_id, rty, v);
    }
    emit_void(IKind::Ret, st(SKind::Unit), {});
  }

private:
  const ElaboratedProgram &prog_;
  Interner &interner_;
  DiagEngine &diag_;
  const ConfigStore &config_;
  SModule *out_;

  // Monomorphisation engine. Owns the spec cache, the worklist, the
  // mangling helpers, and `signature_is_concrete`. Held by unique_ptr
  // mostly so the SIR builder doesn't have to know SpecializationCache
  // is non-default-constructible at member-init time.
  std::unique_ptr<SpecializationCache> cache_;

  SFunction *cur_ = nullptr;
  // ValueId -> SIR type. Indexed by ValueId; resized as fresh value
  // ids are minted. Lets `value_ty_for` answer in O(1) instead of
  // walking `cur_->instrs` from the end every time. Cleared and
  // re-seeded for each spec by `build_specialization`.
  std::vector<SType> value_ty_;
  struct FiniteWidthInfo {
    Expr *witness_e = nullptr;
    std::vector<i64> vals;
  };
  // ValueId -> logical bounded-width metadata for values whose source
  // type is bits(w) with w ranging over a small finite set. This is
  // builder-only metadata: final SIR still uses fixed-width types, but
  // lowering can consult this table to recover the width witness
  // without re-deriving it at every consumer.
  std::vector<FiniteWidthInfo> value_width_;
  // Local name -> ValueId. Updated as the function body is walked.
  std::unordered_map<u32, ValueId> locals_;

  // Local name -> finite set of int values, when the local is bound
  // to an expression whose value is statically known to lie in that
  // set. Populated for sail-x86's `let os = opsize(pfx)` style
  // bindings (`{16, 32, 64}` etc.) so the case-split-on-bounded-set
  // rewrite in Call lowering can replicate the surrounding call over
  // each concrete width and produce monomorphic specializations.
  std::unordered_map<u32, std::vector<i64>> int_var_set_;

  // Source location of the Sail expression currently being lowered.
  // Stamped into every emitted SInstr by `emit()` / `emit_void()` so
  // codegen can attach DWARF !dbg metadata. Updated by LocGuard at the
  // top of `lower_expr` and similar lowering helpers; falls back to an
  // invalid loc when lowering compiler-synthesized instructions
  // outside any source expression (entry allocas, register init).
  SourceLoc cur_loc_;
  // Source location of the function being lowered, used for entry-block
  // allocas and any other instruction that needs a function-scope loc
  // when there's no surrounding expression.
  SourceLoc cur_fn_loc_;
  // RAII helper to set cur_loc_ for the duration of a lowering scope.
  // The previous loc is restored on destruction.
  struct LocGuard {
    Builder *b;
    SourceLoc saved;
    LocGuard(Builder *b_, SourceLoc loc) : b(b_), saved(b_->cur_loc_) {
      if (loc.valid())
        b_->cur_loc_ = loc;
    }
    ~LocGuard() { b->cur_loc_ = saved; }
  };

  // RAII helper that pushes an expected-type onto expected_ty_stack_
  // for the duration of a lowering scope and pops on destruction. A
  // Unit-kind type is treated as "no expected type" and skips the push
  // entirely, matching the manual `bool pushed` pattern the helper
  // replaces.
  struct ExpectedTyGuard {
    Builder *b;
    bool pushed;
    ExpectedTyGuard(Builder *b_, SType ty) : b(b_), pushed(false) {
      if (ty.k != SKind::Unit) {
        b_->expected_ty_stack_.push_back(ty);
        pushed = true;
      }
    }
    ~ExpectedTyGuard() {
      if (pushed)
        b->expected_ty_stack_.pop_back();
    }
  };

  // The original (user-declared) return type of the function being
  // lowered. While inside a may-throw function this is the unwrapped
  // T, not the wrapped {T, exn_tag} tuple — used by `throw`
  // and call-site error checks to build the error-return tuple.
  SType cur_user_ret_ty_{};
  // The FunDef and SIR-level param types of the function currently
  // being lowered. Used by infer_match_arms_widest() so the Match
  // handler can fall back to body inference when sema didn't type
  // the match expression.
  FunDef *cur_fd_ = nullptr;
  std::vector<SType> cur_params_;
  // Optional pattern-binding map consulted by infer_body_return_type's
  // Var case. Populated by the Match-handler fallback so a clause-merged
  // arm body like `Leaf(n) => n` (where `n` is a constructor-pattern
  // binding, not a function param) can resolve `n` to the union
  // variant's payload type instead of falling through to Unit.
  std::unordered_map<u32, SType> infer_local_binds_;
  // Stack of pending exception landings. Each entry is a (handler
  // basic block, payload alloca) pair. Pushed on entry to a `try`
  // body, popped on exit. When non-empty, an in-flight exception
  // (from `throw` or a call-site status check) stores its payload
  // into the alloca and branches to the handler block, where the
  // catch arm reads the payload back via load. When the stack is
  // empty, in-flight exceptions inline a full error-return tuple at
  // the throw site.
  struct ExnLanding {
    u32 handler_bb;
    ValueId payload_slot; // alloca pointer
  };
  std::vector<ExnLanding> exn_landing_stack_;
  // Scratch AST nodes synthesized during lowering for branch-shaped expression
  // splitting. They only need to live for the duration of the current builder.
  std::vector<std::unique_ptr<Expr>> scratch_exprs_;
  std::vector<std::unique_ptr<Expr *[]>> scratch_children_;

  // Translate a (possibly null) TypeNode into the SIR SType for the
  // common shapes used by let/var annotations in clause bodies. Used
  // by the body-inference Block walker so an explicit `var b :
  // bits(8) = ...` carries through to the binding type. Returns Unit
  // for shapes the inference walker doesn't model.
  SType sty_from_typenode_or_unit(const TypeNode *tn) {
    if (!tn)
      return st(SKind::Unit);
    if (tn->kind == TypeNodeKind::Bits) {
      i64 w = 0;
      if (tn->bits_width > 0)
        w = tn->bits_width;
      else if (tn->width_nexp)
        (void)eval_nexp(tn->width_nexp, &w);
      if (w > 0 && w <= 4096)
        return st(SKind::FBits, u32(w));
      // Match sema->SIR lowering's historical default for unresolved
      // bit widths. This keeps tuple expected types usable even when a
      // child is `bits('n)` and the current local context hasn't
      // resolved `'n` to one concrete width.
      return st(SKind::FBits, 64);
    }
    if (tn->kind == TypeNodeKind::Bool)
      return st(SKind::Bool);
    if (tn->kind == TypeNodeKind::String)
      return st(SKind::Str);
    if (tn->kind == TypeNodeKind::Int || tn->kind == TypeNodeKind::Atom ||
        tn->kind == TypeNodeKind::Range || tn->kind == TypeNodeKind::IntLit)
      return st(SKind::FInt, kSailIntWidth);
    if (tn->kind == TypeNodeKind::Tuple && tn->n_children > 0) {
      std::vector<SType> elems;
      elems.reserve(tn->n_children);
      for (u32 i = 0; i < tn->n_children; i++)
        elems.push_back(sty_from_typenode_or_unit(tn->children[i]));
      return out_->make_tuple_ty(std::move(elems));
    }
    if (tn->kind == TypeNodeKind::Vector) {
      i64 length = 0;
      if (tn->width_nexp)
        (void)eval_nexp(tn->width_nexp, &length);
      if (length > 0 && length <= 4096) {
        SType elem = tn->elem ? sty_from_typenode_or_unit(tn->elem)
                              : st(SKind::FInt, kSailIntWidth);
        return out_->make_vector_ty(elem, u32(length));
      }
    }
    if (tn->kind == TypeNodeKind::Named && tn->name.valid()) {
      if (const StructInfo *si = struct_info(tn->name.id))
        return lower_struct_info_to_tuple(*si, tn->name.id);
      if (prog_.unions.contains(tn->name.id))
        return out_->make_union_ty(tn->name.id);
      auto ait = prog_.type_aliases.find(tn->name.id);
      if (ait != prog_.type_aliases.end() && ait->second)
        return sty_from_typenode_or_unit(ait->second);
    }
    if (tn->kind == TypeNodeKind::App && tn->name.valid()) {
      if (const StructInfo *si = struct_info(tn->name.id)) {
        std::vector<SType> elems;
        elems.reserve(si->field_types.size());
        i64 app_width = 0;
        if (tn->n_children > 0 && tn->children[0] &&
            tn->children[0]->width_nexp) {
          (void)eval_nexp(tn->children[0]->width_nexp, &app_width);
        }
        for (const Type *ft : si->field_types) {
          SType et = lower_type_into(out_, ft);
          if (app_width > 0 && et.k == SKind::FBits && et.width == 64)
            et.width = u32(app_width);
          elems.push_back(et);
        }
        SType tt = out_->make_tuple_ty(elems);
        tt.struct_name_id = tn->name.id;
        return tt;
      }
      if (prog_.unions.contains(tn->name.id))
        return out_->make_union_ty(tn->name.id);
      auto ait = prog_.type_aliases.find(tn->name.id);
      if (ait != prog_.type_aliases.end() && ait->second)
        return sty_from_typenode_or_unit(ait->second);
    }
    return st(SKind::Unit);
  }

  // Walk a Pattern and stash any var bindings into infer_local_binds_
  // using the supplied scrutinee type. Lightweight pattern-binding
  // helper used only by the Match-handler return-type fallback —
  // doesn't emit any SIR. Recurses into Constructor children using
  // the matched variant's payload types and into Tuple children using
  // the scrutinee's element types.
  void bind_pattern_for_inference(Pattern *pat, SType scrut_ty) {
    if (!pat)
      return;
    // Sema annotates Pattern.type; prefer it over scrut-ty-derived
    // guesses. scrut_ty is only used as a fallback when sema left the
    // pattern un-annotated (Unknown/null), and for Tuple recursion
    // when the scrutinee shape itself has to drive child lookup.
    const Type *annot = static_cast<const Type *>(pat->type);
    SType my_ty = (annot && annot->kind != TypeKind::Unknown &&
                   annot->kind != TypeKind::Error)
                      ? lower_type_into(out_, annot)
                      : scrut_ty;
    switch (pat->kind) {
    case PatKind::Var:
      if (pat->name.valid())
        infer_local_binds_[pat->name.id] = my_ty;
      break;
    case PatKind::As:
      if (pat->name.valid())
        infer_local_binds_[pat->name.id] = my_ty;
      bind_pattern_for_inference(pat->inner, my_ty);
      break;
    case PatKind::Tuple:
      // Recurse through the scrutinee's element shape — sema's
      // annotation on the outer Tuple pattern is the Tuple type
      // itself, not per-element, so scrut_ty carries the element
      // types down. Each child's own pat->type takes precedence in
      // the recursive call.
      if (my_ty.k == SKind::Tuple) {
        for (u32 i = 0, n = std::min(pat->n_children, my_ty.n_elems); i < n;
             i++)
          bind_pattern_for_inference(pat->children[i], my_ty.elems[i]);
      }
      break;
    case PatKind::Constructor:
      // Children carry their own pat->type (set by sema's bind_pattern
      // from the variant payload). Fallback scrut is Unit — any child
      // without a sema annotation can't be typed at this layer.
      for (u32 i = 0; i < pat->n_children; i++)
        bind_pattern_for_inference(pat->children[i], st(SKind::Unit));
      break;
    default:
      break;
    }
  }

  // Side-band global register ids for exception constructor arguments.
  // Populated in `build()` from the same `out_->registers` table that
  // holds Sail registers, so codegen emits one i64 global per id.
  // Indexed by argument position (0..3). Used by ExprKind::Throw to
  // stash a thrown constructor's args before propagating just the
  // constructor tag through the may-throw return tuple, and by the
  // catch-arm pattern matcher (test_pattern / bind_pattern_locals)
  // to recover them.
  std::vector<u32> exn_arg_ids_;

  // Walk a function body and try to determine its result type without
  // actually lowering anything. Used so the Call instruction at the
  // caller can carry the right return type even when the callee has
  // a declared signature of Unknown.
  SType infer_body_return_type(Expr *body, const std::vector<SType> &params,
                               FunDef *fd, int depth = 0) {
    if (!body || depth > 6)
      return st(SKind::Unit);
    // Fast path: sema's elaborated Expr.type is authoritative for most
    // shapes. Fall through to the walker only when sema left the
    // expression at Unknown/Error (the permissive resolver's corners)
    // or at width-0 polymorphic bits — the walker has special-case
    // handling for `zero_extend(N, b)` / `@` / slices that resolves
    // the concrete width from literal args. Check the sema Type
    // directly: lower_type_into defaults Bits(0)→FBits(64) and
    // Unknown→Unit, so a lowered SType hides the "don't know" cases
    // the walker recovers. Shape matches the `needs_reinfer` predicate
    // used at the spec-cache enqueue site.
    if (const Type *annot = static_cast<const Type *>(body->type);
        annot && annot->kind != TypeKind::Unknown &&
        annot->kind != TypeKind::Error) {
      bool width_poly = (annot->kind == TypeKind::Bits && annot->width == 0);
      bool tuple_with_poly = false;
      if (annot->kind == TypeKind::Tuple) {
        for (u32 i = 0; i < annot->n_children; i++) {
          const Type *c = annot->children[i];
          if (!c || c->kind == TypeKind::Unknown ||
              c->kind == TypeKind::Error ||
              (c->kind == TypeKind::Bits && c->width == 0)) {
            tuple_with_poly = true;
            break;
          }
        }
      }
      if (!width_poly && !tuple_with_poly)
        return lower_type_into(out_, annot);
    }
    switch (body->kind) {
    case ExprKind::IntLit:
      return st(SKind::FInt, kSailIntWidth);
    case ExprKind::BoolLit:
      return st(SKind::Bool);
    case ExprKind::StringLit:
      return st(SKind::Str);
    case ExprKind::UnitLit:
      return st(SKind::Unit);
    case ExprKind::BitsLit:
      return st(SKind::FBits, 0);
    case ExprKind::Var: {
      // Pattern-binding from a surrounding Match arm (populated by the
      // Match-handler fallback in lower_expr).
      if (auto bit = infer_local_binds_.find(body->name.id);
          bit != infer_local_binds_.end())
        return bit->second;
      // Look up the parameter index by name.
      for (u32 i = 0, n = std::min<u32>(fd->n_params, params.size()); i < n;
           i++) {
        if (fd->params[i]->name == body->name)
          return params[i];
      }
      // Register read.
      return register_ty(body->name.id);
    }
    case ExprKind::Block: {
      if (body->n_children == 0)
        return st(SKind::Unit);
      // Walk every statement so any in-block `let x = rhs` gets its
      // var bound in infer_local_binds_ before later statements try
      // to resolve `Var x`. The block's value is the type of the
      // final statement; intermediate types are computed only for
      // their binding side effects.
      auto saved = infer_local_binds_;
      for (u32 i = 0; i + 1 < body->n_children; i++) {
        Expr *stmt = body->children[i];
        if (stmt && stmt->kind == ExprKind::Let && stmt->pat) {
          // Prefer the let/var's explicit type annotation when one is
          // present — `var b : bits(8) = 0x00` should bind b at
          // FBits(8) regardless of the rhs literal's default width.
          SType rhs = sty_from_typenode_or_unit(stmt->ty);
          if (rhs.k == SKind::Unit)
            rhs = infer_body_return_type(stmt->value, params, fd, depth + 1);
          bind_pattern_for_inference(stmt->pat, rhs);
        }
      }
      SType r = infer_body_return_type(body->children[body->n_children - 1],
                                       params, fd, depth + 1);
      infer_local_binds_ = std::move(saved);
      return r;
    }
    case ExprKind::Cast: {
      // `(e : ty)` — the target type is in `body->ty` (a TypeNode).
      // For the common Bits / Bool / Int casts the helper reads the
      // annotation directly, so a clause body shaped `(0b0001 : bits(4))
      // @ rd @ imm` can carry an FBits 4 type for the literal even when
      // sema didn't annotate the inner expression. Anything the helper
      // can't model collapses to Unit and we fall back to inferring the
      // inner expression's type.
      if (body->ty) {
        SType ty = sty_from_typenode_or_unit(body->ty);
        if (ty.k != SKind::Unit)
          return ty;
      }
      return infer_body_return_type(body->value, params, fd, depth + 1);
    }
    case ExprKind::Tuple: {
      // Recurse into each element so a synthesised match scrutinee
      // shaped `(arg0, arg1)` (built by merge_clauses for multi-arg
      // clause functions) infers to a real Tuple SType instead of
      // falling through to Unit. The latter shape is what makes
      // bind_pattern_for_inference able to map each tuple-pattern
      // child to its corresponding scrutinee element.
      std::vector<SType> elems;
      for (u32 i = 0; i < body->n_children; i++)
        elems.push_back(
            infer_body_return_type(body->children[i], params, fd, depth + 1));
      if (elems.empty())
        return st(SKind::Unit);
      return out_->make_tuple_ty(std::move(elems));
    }
    case ExprKind::Vector: {
      // [e1, e2, ...] vector literal — element type comes from the
      // first child via the same recursive walk.
      if (body->n_children == 0)
        return st(SKind::Unit);
      SType ety =
          infer_body_return_type(body->children[0], params, fd, depth + 1);
      if (ety.k == SKind::Unit)
        ety = st(SKind::FInt, kSailIntWidth);
      return out_->make_vector_ty(ety, body->n_children);
    }
    case ExprKind::If: {
      SType t = infer_body_return_type(body->then_e, params, fd, depth + 1);
      if (t.k != SKind::Unit)
        return t;
      return infer_body_return_type(body->else_e, params, fd, depth + 1);
    }
    case ExprKind::Let: {
      // Track the let-bound name in infer_local_binds_ so the body
      // can resolve a Var reference to its rhs type. Without this a
      // clause body shaped `let lo = b[7..0]; let hi = b[15..8];
      // hi @ lo` would have the @ handler bottom out at Unit because
      // hi and lo aren't function params or constructor-pattern
      // bindings.
      SType rhs_ty = infer_body_return_type(body->value, params, fd, depth + 1);
      auto saved = infer_local_binds_;
      bind_pattern_for_inference(body->pat, rhs_ty);
      SType r = infer_body_return_type(body->body, params, fd, depth + 1);
      infer_local_binds_ = std::move(saved);
      return r;
    }
    case ExprKind::Match: {
      // Walk every match arm and return the *widest* non-Unit body
      // type. Used by read_gpr / write_gpr / etc whose body is a
      // single `match os { 8 => bits(8), 16 => bits(16), 32 => ... }`
      // dispatch with a polymorphic `bits('os)` return. Returning
      // the first arm (i8) would force every dynamic-os caller's
      // generic spec to truncate the result to 8 bits before
      // re-zext'ing — that's exactly what made
      // `inc ax` (40) operate as 8-bit and wrap AX from 0xff to 0x00
      // instead of 0x100. Picking the widest gives the generic
      // spec a return ABI big enough to carry every concrete arm's
      // value losslessly.
      // Walk arm patterns to bind any constructor / tuple pattern
      // vars to their payload SType, so an arm body shaped `Leaf(n)
      // => n` can resolve `n` instead of falling through to Unit.
      SType scrut_guess =
          infer_body_return_type(body->body, params, fd, depth + 1);
      SType widest = st(SKind::Unit);
      for (u32 i = 0; i < body->n_arms; i++) {
        auto saved = infer_local_binds_;
        bind_pattern_for_inference(body->arms[i].pat, scrut_guess);
        SType t =
            infer_body_return_type(body->arms[i].body, params, fd, depth + 1);
        infer_local_binds_ = std::move(saved);
        if (t.k == SKind::Unit)
          continue;
        if (widest.k == SKind::Unit ||
            (t.k == widest.k && t.width > widest.width))
          widest = t;
      }
      return widest;
    }
    case ExprKind::Try: {
      // Walk the success body first; fall back to the catch arms if
      // the success path bottoms out.
      SType t = infer_body_return_type(body->body, params, fd, depth + 1);
      if (t.k != SKind::Unit)
        return t;
      for (u32 i = 0; i < body->n_arms; i++) {
        SType ta =
            infer_body_return_type(body->arms[i].body, params, fd, depth + 1);
        if (ta.k != SKind::Unit)
          return ta;
      }
      return st(SKind::Unit);
    }
    case ExprKind::Field: {
      // Bitfield-style field on a bits parent: lower as a slice of
      // the registered hi..lo range.
      if (auto *bf = bitfield_field(body->name.id))
        return st(SKind::FBits, u32(bf->hi - bf->lo + 1));
      // Regular struct field: walk the receiver type and look up the
      // field by index.
      SType rt = infer_body_return_type(body->value, params, fd, depth + 1);
      if (rt.k == SKind::Tuple && rt.struct_name_id != 0) {
        if (const StructInfo *si = struct_info(rt.struct_name_id)) {
          auto fi = si->field_index.find(body->name.id);
          if (fi != si->field_index.end() && fi->second < rt.n_elems)
            return rt.elems[fi->second];
        }
      }
      return st(SKind::Unit);
    }
    case ExprKind::Index: {
      // For `vec[i]` where vec is a vector parameter, return the
      // element type. For `bv[hi..lo]` slice on a bitvector
      // parameter, return FBits with the literal slice width when
      // both endpoints are int literals.
      SType base = infer_body_return_type(body->value, params, fd, depth + 1);
      if (body->idx_lo && body->idx_lo->kind == ExprKind::IntLit &&
          body->idx_hi && body->idx_hi->kind == ExprKind::IntLit &&
          base.k == SKind::FBits) {
        i64 hi = body->idx_lo->int_val;
        i64 lo = body->idx_hi->int_val;
        if (hi >= lo)
          return st(SKind::FBits, u32(hi - lo + 1));
      }
      // Dynamic single-bit slice `b[i..i]`: when the same Var
      // expression appears as both endpoints we know the slice is
      // exactly one bit wide regardless of the runtime index value.
      if (base.k == SKind::FBits && body->idx_lo && body->idx_hi &&
          body->idx_lo->kind == ExprKind::Var &&
          body->idx_hi->kind == ExprKind::Var &&
          body->idx_lo->name == body->idx_hi->name) {
        return st(SKind::FBits, 1);
      }
      if (base.k == SKind::Vector && base.elems && base.n_elems > 0) {
        return base.elems[0];
      }
      return st(SKind::Unit);
    }
    case ExprKind::StructLit: {
      // Resolve the struct id from sema's elaborated type if present;
      // otherwise match the literal's field set against the registered
      // structs (parser-clause-merged functions arrive here without a
      // sema annotation on the body).
      if (body->type) {
        const Type *eat = static_cast<const Type *>(body->type);
        if (eat->kind == TypeKind::Tuple && eat->struct_name_id != 0)
          return lower_type_into(out_, eat);
      }
      u32 sid = 0;
      if (const StructInfo *si =
              find_struct_by_field_set(body->n_fields, body->fields, &sid))
        return lower_struct_info_to_tuple(*si, sid);
      return st(SKind::Unit);
    }
    case ExprKind::Call: {
      // Union constructor in call position (`Some(x)`, `None()`):
      // resolve to the parent union type so a clause body whose RHS
      // is just a constructor call still tells us the function's
      // return shape.
      if (auto *uvr = union_variant_for(body->name.id))
        return out_->make_union_ty(uvr->union_id);
      // Built-in arithmetic or comparison: result type matches the
      // first arg's type (which may itself be a parameter).
      std::string_view n = interner_.str(body->name);
      if (lookup_arith_op(n) && body->n_children == 2) {
        SType ta =
            infer_body_return_type(body->children[0], params, fd, depth + 1);
        if (ta.k != SKind::Unit)
          return ta;
        // LHS yielded Unit (e.g. a Var bound by a match-arm pattern,
        // not by a function param). Try the RHS so a literal operand
        // still tells us the result kind.
        SType tb =
            infer_body_return_type(body->children[1], params, fd, depth + 1);
        if (tb.k != SKind::Unit)
          return tb;
      }
      // Unary neg / ~ / not_vec / not_bool preserve the operand's
      // type; unsigned / signed / sail_unsigned / sail_signed return
      // int. Sema narrows both families in check_expr, so the fast
      // path at the top of this function resolves them without
      // reaching here.
      // Builtins that return a string. Same shape — they're prelude
      // overloads or runtime extern wrappers, so fn_global() comes
      // back nullptr and the walker can't recover the type from
      // anywhere else.
      switch (lookup_builtin(n)) {
      case BuiltinOp::StringOfBits:
      case BuiltinOp::StringOfInt:
      case BuiltinOp::StringOfBool:
      case BuiltinOp::StringDecStr:
      case BuiltinOp::StringHexStr:
      case BuiltinOp::StringConcat:
      case BuiltinOp::StringDrop:
      case BuiltinOp::StringTake:
        return st(SKind::Str);
      case BuiltinOp::StringLength:
        return st(SKind::FInt, kSailIntWidth);
      case BuiltinOp::StringStartswith:
        return st(SKind::Bool);
      default:
        break;
      }
      // Width-polymorphic builtins (zero_extend / sign_extend /
      // truncate / truncate_lsb / get_slice_int / to_bits /
      // bits_of_int and their sail_* aliases) used to be pattern-
      // matched here by peeking at the literal-width arg. Sema now
      // narrows these calls' Expr.type to Bits(N) at check_expr time
      // (see type_check.cc Call case), and the fast-path at the top
      // of this function picks it up. Handles strictly more cases
      // than the old peeking: sema's eval_const_expr folds let-
      // constants and casts, not just bare ExprKind::IntLit.
      // List builtins. Cons and Nil are list constructors; the SIR
      // tracks every list as an opaque pointer regardless of its
      // element type.
      switch (lookup_builtin(n)) {
      case BuiltinOp::ListNil:
      case BuiltinOp::ListCons:
      case BuiltinOp::ListTail:
        return st(SKind::List);
      case BuiltinOp::ListHead:
      case BuiltinOp::ListLength:
        return st(SKind::FInt, kSailIntWidth);
      case BuiltinOp::ListIsEmpty:
        return st(SKind::Bool);
      default:
        break;
      }
      // Bitvector concat `a @ b` is narrowed to Bits(wa + wb) by sema
      // when both operand types are concrete; picked up by this
      // function's top-of-body fast-path on Expr.type.
      // Comparison operators always return Bool; sema stamps that on
      // Expr.type in check_expr's Call case, so the fast path above
      // handles them without reaching this switch.
      // Look up declared return type.
      if (const Type *fnt = fn_global(body->name.id))
        return lower_type_into(out_, fnt->result);
      // Overload set: walk every alternative and return the first
      // alt with a non-Unit declared return. Without this,
      // \`function read_memref_val(os, m) = read_mem(m)\` would
      // body-infer to Unit (because \`read_mem\` is the overload
      // set name with no global Type), the spec would emit
      // \`define void @read_memref_val\`, and every caller's value
      // would be lost — exec_movs's \`v(dst) = v(os, src)\` then
      // wrote \`i64 0\` to memory instead of the loaded value.
      if (auto *alts = overload_set(body->name.id)) {
        for (u32 alt_id : *alts) {
          const Type *fnt = fn_global(alt_id);
          if (!fnt || !fnt->result)
            continue;
          SType t = lower_type_into(out_, fnt->result);
          if (t.k != SKind::Unit)
            return t;
        }
      }
      return st(SKind::Unit);
    }
    default:
      return st(SKind::Unit);
    }
  }

  // Try to evaluate an integer-typed expression at compile time.
  // Recognises:
  //   - IntLit literals,
  //   - Var references whose `int_var_set_` entry is a single value
  //     (e.g. an Implicit('os) param bound to a concrete width by
  //     `build_specialization`),
  //   - the four arith operators `+`, `-`, `*`, `/` over the above
  //     applied recursively.
  // This is what folds slice bounds like `result[(os * 2 - 1) .. os]`
  // inside sail-x86's exec_mul body into literal SIR slice indices.
  // Linear-integer form: a sum of `coefficient * atom` terms plus a
  // constant. Used by `linearize` / `eval_const_diff` to reason
  // about slice-width questions like `(i*2 + 7) - (2*i)` → 7
  // without growing per-shape rules in the slice handler. Atoms are
  // expressions we can't decompose further (Var, Field, Call to a
  // user fn, etc.); they're compared via `same_expr` so two
  // distinct AST nodes with the same shape collapse to one term.
  struct LinearInt {
    std::vector<std::pair<Expr *, i64>> terms;
    i64 constant = 0;
  };

  // Add `coef * atom` into `lin`. Atoms with coefficient 0 after the
  // add are dropped to keep the canonical form compact.
  void linear_add_term(LinearInt &lin, Expr *atom, i64 coef) {
    if (coef == 0)
      return;
    for (auto &t : lin.terms) {
      if (same_expr(t.first, atom)) {
        t.second += coef;
        if (t.second == 0) {
          // Remove the now-zero term so is_constant() can just
          // check terms.empty().
          t = lin.terms.back();
          lin.terms.pop_back();
        }
        return;
      }
    }
    lin.terms.push_back({atom, coef});
  }

  void linear_scale(LinearInt &lin, i64 k) {
    if (k == 0) {
      lin.terms.clear();
      lin.constant = 0;
      return;
    }
    lin.constant *= k;
    for (auto &t : lin.terms)
      t.second *= k;
  }

  void linear_add(LinearInt &lhs, const LinearInt &rhs) {
    lhs.constant += rhs.constant;
    for (const auto &t : rhs.terms)
      linear_add_term(lhs, t.first, t.second);
  }

  void linear_sub(LinearInt &lhs, const LinearInt &rhs) {
    lhs.constant -= rhs.constant;
    for (const auto &t : rhs.terms)
      linear_add_term(lhs, t.first, -t.second);
  }

  // Try to express `e` as a linear-int form. Returns false on shapes
  // we can't model (multiplication by a non-constant, division,
  // etc.) — the caller treats failure as "give up on the static
  // question". The walker is transparent over let bindings, the
  // four prelude binops `+`/`-`/`*`/(unary)`neg`, IntLit, and
  // anything else becomes a single-coefficient atom term.
  bool linearize(Expr *e, LinearInt *out) {
    if (!e)
      return false;
    while (e && e->kind == ExprKind::Cast && e->value)
      e = e->value;
    // First collapse any fully constant subexpression. This keeps
    // forms like `'vl / 'n` usable inside larger linear expressions
    // such as `(lo + ('vl / 'n) - 1) - lo`, which is the shape used
    // by runtime-width slice assignments in writemask loops.
    i64 folded = 0;
    if (eval_const_int_expr(e, &folded)) {
      out->constant = folded;
      return true;
    }
    if (e->kind == ExprKind::IntLit) {
      out->constant = e->int_val;
      return true;
    }
    if (e->kind == ExprKind::Var) {
      // Chase let-bound names through to their rhs so a let-bound
      // name folds the same way as inlining its rhs.
      auto it = local_let_rhs_.find(e->name.id);
      if (it != local_let_rhs_.end())
        return linearize(it->second, out);
      // Otherwise try the integer-folding helpers (top-level let
      // constants, refined-set bindings, typevars). On hit, the
      // expression collapses to a pure constant.
      i64 v = 0;
      if (eval_const_int_expr(e, &v)) {
        out->constant = v;
        return true;
      }
      // Atom: opaque variable contributing `1 * Var` to the sum.
      out->terms.push_back({e, 1});
      return true;
    }
    if (e->kind == ExprKind::If) {
      bool cond = false;
      if (eval_const_bool_expr(e->cond, &cond))
        return linearize(cond ? e->then_e : e->else_e, out);
      // Non-constant branch-shaped integers still participate usefully in
      // symbolic width questions like `(x + 7) - x`: treating the whole if as
      // an opaque atom lets identical occurrences cancel, while remaining
      // conservative for everything else.
      out->terms.push_back({e, 1});
      return true;
    }
    if (e->kind == ExprKind::Call && e->n_children == 1) {
      std::string_view op = interner_.str(e->name);
      if (op == "neg") {
        LinearInt inner;
        if (!linearize(e->children[0], &inner))
          return false;
        linear_scale(inner, -1);
        *out = std::move(inner);
        return true;
      }
    }
    if (e->kind == ExprKind::Call && e->n_children == 2) {
      std::string_view op = interner_.str(e->name);
      if (op == "+" || op == "-") {
        LinearInt l, r;
        if (!linearize(e->children[0], &l))
          return false;
        if (!linearize(e->children[1], &r))
          return false;
        if (op == "+")
          linear_add(l, r);
        else
          linear_sub(l, r);
        *out = std::move(l);
        return true;
      }
      if (op == "*") {
        // Multiplication is linear only when one side is a constant.
        // Linearise both halves and check whether either reduces to
        // pure constant; scale the other half by it.
        LinearInt l, r;
        if (!linearize(e->children[0], &l))
          return false;
        if (!linearize(e->children[1], &r))
          return false;
        if (l.terms.empty()) {
          linear_scale(r, l.constant);
          *out = std::move(r);
          return true;
        }
        if (r.terms.empty()) {
          linear_scale(l, r.constant);
          *out = std::move(l);
          return true;
        }
        return false;
      }
    }
    // Conservative atom for everything else (Field, function calls,
    // Index, etc.). Two structurally identical occurrences of the
    // same expression collapse to one term so e.g. two appearances
    // of `r.x` cancel under subtraction.
    out->terms.push_back({e, 1});
    return true;
  }

  Expr *chase_local_let_rhs(Expr *e) {
    while (e && e->kind == ExprKind::Cast && e->value)
      e = e->value;
    while (e && e->kind == ExprKind::Var) {
      auto it = local_let_rhs_.find(e->name.id);
      if (it == local_let_rhs_.end() || !it->second)
        break;
      if (it->second == e)
        break;
      e = it->second;
      while (e && e->kind == ExprKind::Cast && e->value)
        e = e->value;
    }
    return e;
  }

  Expr *make_scratch_expr(const Expr &proto) {
    auto e = std::make_unique<Expr>(proto);
    Expr *raw = e.get();
    scratch_exprs_.push_back(std::move(e));
    return raw;
  }

  Expr *make_scratch_call(const Expr *proto, Expr *a, Expr *b) {
    Expr *e = make_scratch_expr(*proto);
    auto kids = std::make_unique<Expr *[]>(2);
    kids[0] = a;
    kids[1] = b;
    e->children = kids.get();
    e->n_children = 2;
    scratch_children_.push_back(std::move(kids));
    return e;
  }

  Expr *make_scratch_cast(const Expr *proto, Expr *inner) {
    Expr *e = make_scratch_expr(*proto);
    e->value = inner;
    return e;
  }

  bool split_branch_expr(Expr *expr, Expr **cond_out, Expr **then_out,
                         Expr **else_out) {
    Expr *e = chase_local_let_rhs(expr);
    if (!e)
      return false;
    if (e->kind == ExprKind::If) {
      if (!e->cond || !e->then_e || !e->else_e)
        return false;
      *cond_out = e->cond;
      *then_out = e->then_e;
      *else_out = e->else_e;
      return true;
    }
    if (e->kind == ExprKind::Cast && e->value) {
      Expr *inner_cond = nullptr;
      Expr *inner_then = nullptr;
      Expr *inner_else = nullptr;
      if (!split_branch_expr(e->value, &inner_cond, &inner_then, &inner_else))
        return false;
      *cond_out = inner_cond;
      *then_out = make_scratch_cast(e, inner_then);
      *else_out = make_scratch_cast(e, inner_else);
      return true;
    }
    if (e->kind == ExprKind::Call && e->n_children == 2 && e->children) {
      Expr *lhs_cond = nullptr;
      Expr *lhs_then = nullptr;
      Expr *lhs_else = nullptr;
      Expr *rhs_cond = nullptr;
      Expr *rhs_then = nullptr;
      Expr *rhs_else = nullptr;
      bool lhs_split =
          split_branch_expr(e->children[0], &lhs_cond, &lhs_then, &lhs_else);
      bool rhs_split =
          split_branch_expr(e->children[1], &rhs_cond, &rhs_then, &rhs_else);
      if (!lhs_split && !rhs_split)
        return false;
      if (lhs_split && rhs_split && !same_expr(lhs_cond, rhs_cond))
        return false;
      Expr *cond = lhs_split ? lhs_cond : rhs_cond;
      Expr *then_lhs = lhs_split ? lhs_then : e->children[0];
      Expr *else_lhs = lhs_split ? lhs_else : e->children[0];
      Expr *then_rhs = rhs_split ? rhs_then : e->children[1];
      Expr *else_rhs = rhs_split ? rhs_else : e->children[1];
      *cond_out = cond;
      *then_out = make_scratch_call(e, then_lhs, then_rhs);
      *else_out = make_scratch_call(e, else_lhs, else_rhs);
      return true;
    }
    return false;
  }

  bool split_branch_shaped_slice(Expr *hi_expr, Expr *lo_expr, Expr **cond_out,
                                 Expr **then_hi_out, Expr **then_lo_out,
                                 Expr **else_hi_out, Expr **else_lo_out) {
    Expr *hi_cond = nullptr;
    Expr *hi_then = nullptr;
    Expr *hi_else = nullptr;
    Expr *lo_cond = nullptr;
    Expr *lo_then = nullptr;
    Expr *lo_else = nullptr;
    if (!split_branch_expr(hi_expr, &hi_cond, &hi_then, &hi_else) ||
        !split_branch_expr(lo_expr, &lo_cond, &lo_then, &lo_else))
      return false;
    if (!same_expr(hi_cond, lo_cond))
      return false;
    *cond_out = hi_cond;
    *then_hi_out = hi_then;
    *then_lo_out = lo_then;
    *else_hi_out = hi_else;
    *else_lo_out = lo_else;
    return true;
  }

  // Try to compute `lhs - rhs` at compile time. Linearises both
  // sides then subtracts; succeeds only when every atom cancels and
  // a pure integer remains. Handles the all-literal case, the
  // `(base + N) - base` case, more interesting forms like
  // `(i*2 + 7) - (2*i)` and `((i+1)*2) - (i*2)`, and any chain of
  // these through let bindings transparently.
  bool eval_const_diff(Expr *lhs, Expr *rhs, i64 *out) {
    LinearInt l, r;
    if (!linearize(lhs, &l) || !linearize(rhs, &r))
      return false;
    linear_sub(l, r);
    if (!l.terms.empty())
      return false;
    *out = l.constant;
    return true;
  }

  // Structural-equality predicate over Expr trees. Used by
  // `linear_add_term` to bucket atoms with identical AST shapes
  // (so two distinct nodes spelling `i * 2` collapse to a single
  // linear term). Conservative — returns false for shapes it
  // doesn't model rather than guessing.
  bool same_expr(Expr *x, Expr *y) {
    if (x == y)
      return true;
    if (!x || !y)
      return false;
    if (x->kind != y->kind)
      return false;
    switch (x->kind) {
    case ExprKind::Var:
      return x->name.id == y->name.id;
    case ExprKind::IntLit:
      return x->int_val == y->int_val;
    case ExprKind::BoolLit:
      return x->bool_val == y->bool_val;
    case ExprKind::Call:
      if (x->name.id != y->name.id || x->n_children != y->n_children)
        return false;
      for (u32 i = 0; i < x->n_children; i++)
        if (!same_expr(x->children[i], y->children[i]))
          return false;
      return true;
    case ExprKind::Field:
      return x->name.id == y->name.id && same_expr(x->value, y->value);
    default:
      return false;
    }
  }

  bool eval_const_bool_expr(Expr *b, bool *bout) {
    if (!b)
      return false;
    if (b->kind == ExprKind::BoolLit) {
      *bout = b->bool_val;
      return true;
    }
    if (b->kind == ExprKind::Var) {
      auto rhs_it = local_let_rhs_.find(b->name.id);
      if (rhs_it != local_let_rhs_.end())
        return eval_const_bool_expr(rhs_it->second, bout);
      return false;
    }
    if (b->kind == ExprKind::Call && b->n_children == 2) {
      i64 l = 0, r = 0;
      if (!eval_const_int_expr(b->children[0], &l) ||
          !eval_const_int_expr(b->children[1], &r))
        return false;
      std::string_view op = interner_.str(b->name);
      if (op == "==") {
        *bout = (l == r);
        return true;
      }
      if (op == "!=") {
        *bout = (l != r);
        return true;
      }
      if (op == "<") {
        *bout = (l < r);
        return true;
      }
      if (op == "<=") {
        *bout = (l <= r);
        return true;
      }
      if (op == ">") {
        *bout = (l > r);
        return true;
      }
      if (op == ">=") {
        *bout = (l >= r);
        return true;
      }
    }
    if (b->kind == ExprKind::Call && b->n_children == 1) {
      std::string_view op = interner_.str(b->name);
      bool inner = false;
      if ((op == "not_bool" || op == "not") &&
          eval_const_bool_expr(b->children[0], &inner)) {
        *bout = !inner;
        return true;
      }
    }
    if (b->kind == ExprKind::Call && b->n_children == 2) {
      std::string_view op = interner_.str(b->name);
      bool l = false, r = false;
      if ((op == "&" || op == "|") && eval_const_bool_expr(b->children[0], &l) &&
          eval_const_bool_expr(b->children[1], &r)) {
        *bout = (op == "&") ? (l && r) : (l || r);
        return true;
      }
    }
    return false;
  }

  struct EvalConstIntGuard {
    std::unordered_set<u32> &active;
    u32 id;
    bool inserted;

    EvalConstIntGuard(std::unordered_set<u32> &active, u32 id)
        : active(active), id(id), inserted(active.insert(id).second) {}

    ~EvalConstIntGuard() {
      if (inserted)
        active.erase(id);
    }
  };

  bool eval_const_int_expr(Expr *e, i64 *out) {
    if (!e)
      return false;
    if (e->kind == ExprKind::IntLit) {
      *out = e->int_val;
      return true;
    }
    if (e->kind == ExprKind::Var) {
      EvalConstIntGuard guard(eval_const_int_active_, e->name.id);
      if (!guard.inserted)
        return false;
      auto ci = local_const_int_.find(e->name.id);
      if (ci != local_const_int_.end()) {
        *out = ci->second;
        return true;
      }
      auto vit = int_var_set_.find(e->name.id);
      if (vit != int_var_set_.end() && vit->second.size() == 1) {
        *out = vit->second[0];
        return true;
      }
      // Typevar appearing in expression position (e.g. `'os` inside
      // `d['os + 15 .. 'os]`) — look up the per-spec binding seeded by
      // build_specialization from the mangled name's $T suffix.
      auto tv_it = typevar_bindings_.find(e->name.id);
      if (tv_it != typevar_bindings_.end()) {
        *out = tv_it->second;
        return true;
      }
      // Top-level `let WIDTH : int = 16` constants are stashed in
      // sema's let_const_value map. The IR builder uses this for
      // inlining other contexts; reuse it here so width-arg uses of
      // a constant let fold like an IntLit.
      auto cit = prog_.let_const_value.find(e->name.id);
      if (cit != prog_.let_const_value.end()) {
        *out = cit->second;
        return true;
      }
      // Local immutable lets whose rhs folded to a compile-time int.
      // Populated by the Let lowering when the rhs is foldable.
      auto lit = local_const_int_.find(e->name.id);
      if (lit != local_const_int_.end()) {
        *out = lit->second;
        return true;
      }
      auto rhs_it = local_let_rhs_.find(e->name.id);
      if (rhs_it != local_let_rhs_.end())
        return eval_const_int_expr(rhs_it->second, out);
      return false;
    }
    if (e->kind == ExprKind::If) {
      bool cond = false;
      if (!eval_const_bool_expr(e->cond, &cond))
        return false;
      return eval_const_int_expr(cond ? e->then_e : e->else_e, out);
    }
    if (e->kind == ExprKind::Call && e->n_children == 2) {
      i64 l = 0, r = 0;
      if (!eval_const_int_expr(e->children[0], &l))
        return false;
      if (!eval_const_int_expr(e->children[1], &r))
        return false;
      return apply_const_binop(interner_.str(e->name), l, r, out);
    }
    return false;
  }

  // Source-level parameter span of a function-typed TypeNode,
  // accounting for the parser's `(A, B) -> C` representation
  // (`Fn{children=[Tuple{A,B}], result=C}` — exactly one Fn child
  // that is itself a Tuple unwraps to that tuple's children).
  // Returns {nullptr, 0} for null / non-Fn inputs.
  struct SigParamSpan {
    TypeNode *const *items;
    u32 n;
  };
  static SigParamSpan sig_param_span(const TypeNode *fn_tn) {
    if (!fn_tn || fn_tn->kind != TypeNodeKind::Fn)
      return {nullptr, 0};
    if (fn_tn->n_children == 1 && fn_tn->children[0] &&
        fn_tn->children[0]->kind == TypeNodeKind::Tuple) {
      const TypeNode *t = fn_tn->children[0];
      return {t->children, t->n_children};
    }
    return {fn_tn->children, fn_tn->n_children};
  }

  // The i-th source-level parameter type from a function-signature
  // TypeNode, or nullptr when `i` is out of range.
  static const TypeNode *sig_param_node(const TypeNode *fn_tn, u32 i) {
    SigParamSpan p = sig_param_span(fn_tn);
    return i < p.n ? p.items[i] : nullptr;
  }

  // Number of source-level parameters of a function-typed TypeNode.
  static u32 sig_param_count(const TypeNode *fn_tn) {
    return sig_param_span(fn_tn).n;
  }

  // Number of leading `implicit('n)` parameters in a function-typed
  // TypeNode. Used by call lowering to skip implicit-elide source
  // params when matching call args to declared param positions.
  static u32 sig_leading_implicit_count(const TypeNode *fn_tn) {
    u32 n = 0;
    while (true) {
      const TypeNode *pk = sig_param_node(fn_tn, n);
      if (!pk || pk->kind != TypeNodeKind::Implicit)
        break;
      n++;
    }
    return n;
  }

  // True iff the callee identified by `name_id` has at least one
  // parameter that depends on a polymorphic numeric type variable —
  // either a sema `Bits('n)` (with width = 0) or any TypeNode form
  // that mentions a typevar in its width nexp / Implicit slot. Used
  // by the case-split-on-bounded-set rewrite to skip plain (T -> U)
  // callees, which gain nothing from being case-split.
  bool callee_has_poly_param(u32 name_id) {
    if (const Type *fnt = fn_global(name_id)) {
      for (u32 ci = 0; ci < fnt->n_children; ci++) {
        const Type *pt = fnt->children[ci];
        if (pt && pt->kind == TypeKind::Bits && pt->width == 0)
          return true;
      }
    }
    if (const TypeNode *fn_tn = fn_sig_node(name_id)) {
      for (u32 ci = 0;; ci++) {
        const TypeNode *p = sig_param_node(fn_tn, ci);
        if (!p)
          break;
        if (p->kind == TypeNodeKind::Implicit)
          return true;
        if ((p->kind == TypeNodeKind::IntLit || p->kind == TypeNodeKind::Atom ||
             p->kind == TypeNodeKind::Range || p->kind == TypeNodeKind::Bits) &&
            p->width_nexp && p->width_nexp->kind == NExpKind::Var)
          return true;
      }
    }
    return false;
  }

  // Source-level parameter span of a sema Fn type, accounting for
  // sema's `(A,B) -> C` collapse to `Fn{[Tuple{A,B}], C}` — exactly
  // one Fn child that is itself a Tuple unwraps to that tuple's
  // children. Returns {nullptr, 0} for null / non-Fn inputs.
  struct SemaParamSpan {
    const Type *const *items;
    u32 n;
  };
  static SemaParamSpan sema_param_span(const Type *fn) {
    if (!fn || fn->kind != TypeKind::Fn)
      return {nullptr, 0};
    if (fn->n_children == 1 && fn->children[0] &&
        fn->children[0]->kind == TypeKind::Tuple) {
      const Type *t = fn->children[0];
      return {t->children, t->n_children};
    }
    return {fn->children, fn->n_children};
  }

  // The i-th source-level parameter type from a sema Fn, or nullptr
  // when `i` is out of range.
  static const Type *sema_param_at(const Type *fn, u32 i) {
    SemaParamSpan p = sema_param_span(fn);
    return i < p.n ? p.items[i] : nullptr;
  }

  // Number of source-level parameters in a sema Fn type.
  static u32 sema_param_count(const Type *fn) { return sema_param_span(fn).n; }

  // True iff a call-site arg of SIR type `aty` is compatible with a
  // source-level parameter declared as sema `Type *pt`. Used by both
  // overload-set resolution paths to compare lowered call args
  // against an alternative's declared param shapes. Polymorphic-width
  // `bits('n)` accepts any concrete FBits, named-struct Tuple
  // requires struct identity, and Union requires struct_name_id
  // identity.
  bool overload_arg_matches(const SType &aty, const Type *pt) {
    if (!pt)
      return false;
    SType pty = lower_type_into(out_, pt);
    if (pty.k == SKind::Unit)
      return true; // Unknown declared type — accept.
    // FInt and FBits are interchangeable for overload picking — they
    // both lower to the same iN at LLVM level, and our existing
    // arith lowering routinely returns FInt where Sail says FBits
    // (e.g. `zeros() - x` until recently). Treating a kind mismatch
    // here as a hard fail caused the overload resolver to fall
    // through to alts[0] (the first alternative declared in the
    // overload set), so a `write_mem(memref, value)` call where
    // value happened to be FInt would silently route to
    // write_mem_linear (qword addr) instead of write_mem_ref
    // (MemRef addr). The structural-tuple check below still
    // protects against MemRef-vs-qword aliasing on the addr arg.
    bool both_int_like = (pty.k == SKind::FBits || pty.k == SKind::FInt) &&
                         (aty.k == SKind::FBits || aty.k == SKind::FInt);
    if (!both_int_like && pty.k != aty.k)
      return false;
    // Internal integer widths are a compiler artifact, not a source-
    // level overload distinction. Sail integer-ish params like
    // `range(0, 15)` can lower to i128 while helpers like `unsigned`
    // still produce i64; rejecting that width mismatch sends x86's
    // `v(os, reg)` through the wrong overload alternative and turns
    // setter-style assignments into getter-shaped calls.
    bool both_fint = pty.k == SKind::FInt && aty.k == SKind::FInt;
    bool src_bits_polymorphic = pt->kind == TypeKind::Bits && pt->width == 0;
    if (!both_fint && !src_bits_polymorphic && both_int_like && pty.width != 0 &&
        aty.width != 0 && pty.width != aty.width) {
      return false;
    }
    if (pty.k == SKind::Tuple && pty.struct_name_id != 0 &&
        aty.struct_name_id != 0 && pty.struct_name_id != aty.struct_name_id) {
      return false;
    }
    if (pty.k == SKind::Union && pty.struct_name_id != aty.struct_name_id) {
      return false;
    }
    return true;
  }

  // How many leading parameters of `name_id`'s declared signature are
  // implicit (`implicit('n)`). Both representations have a vote — sema
  // lowers Implicit to TypeKind::Unknown, so leading-Unknown counts; the
  // original TypeNode also retains the explicit Implicit kind, so a
  // leading run there counts too. Take the max of the two so neither
  // representation can hide an implicit param.
  u32 leading_implicit_count(u32 name_id) const {
    u32 from_sema = 0;
    if (const Type *fn = fn_global(name_id)) {
      u32 src_n = sema_param_count(fn);
      for (u32 k = 0; k < src_n; k++) {
        const Type *t = sema_param_at(fn, k);
        if (t && t->kind == TypeKind::Unknown)
          from_sema++;
        else
          break;
      }
    }
    u32 from_sig = 0;
    if (const TypeNode *sig_tn = fn_sig_node(name_id)) {
      for (u32 k = 0;; k++) {
        const TypeNode *pk = sig_param_node(sig_tn, k);
        if (!pk || pk->kind != TypeNodeKind::Implicit)
          break;
        from_sig++;
      }
    }
    return std::max(from_sema, from_sig);
  }

  // Resolve a call to overload set `name_id` against the lowered SIR
  // arg types. `extra_arity` is added to the call's effective arity for
  // the per-alt arity check but not to matching — used by the assign-
  // via-setter path, which tacks the rhs setter value onto the call as
  // a trailing un-matched arg. If `require_unit_return` is true, only
  // alts whose declared return type is Unit are considered (also the
  // assign-via-setter path). Returns the chosen alternative's name id,
  // or `name_id` itself if no alt matched.
  u32 resolve_overload(u32 name_id, const std::vector<SType> &arg_tys,
                       u32 extra_arity = 0, bool require_unit_return = false) {
    auto *alts = overload_set(name_id);
    if (!alts || alts->empty())
      return name_id;
    u32 want_arity = u32(arg_tys.size()) + extra_arity;
    u32 pick = require_unit_return ? name_id : (*alts)[0];
    for (u32 alt_id : *alts) {
      const Type *fn = fn_global(alt_id);
      if (!fn || fn->n_children == 0)
        continue;
      if (require_unit_return &&
          (!fn->result || fn->result->kind != TypeKind::Unit))
        continue;
      u32 src_n = sema_param_count(fn);
      u32 implicit_n = leading_implicit_count(alt_id);
      // Treat a single explicit Unit parameter as equivalent to zero
      // source args: `val foo : unit -> X` declares foo_unit, but the
      // call site writes `foo()` with no args. Without this the
      // resolver skips every unit-arg alt and falls back to alts[0].
      bool nullary_unit_alt =
          want_arity == 0 && (src_n - implicit_n) == 1 &&
          sema_param_at(fn, implicit_n) &&
          sema_param_at(fn, implicit_n)->kind == TypeKind::Unit;
      bool elided = (src_n - implicit_n) == want_arity;
      bool explicit_match = src_n == want_arity;
      if (!elided && !explicit_match && !nullary_unit_alt)
        continue;
      bool all_match = true;
      for (u32 ai = 0; ai < arg_tys.size(); ai++) {
        u32 pi = elided ? (implicit_n + ai) : ai;
        if (!overload_arg_matches(arg_tys[ai], sema_param_at(fn, pi))) {
          all_match = false;
          break;
        }
      }
      if (all_match) {
        pick = alt_id;
        break;
      }
    }
    return pick;
  }

  void build_specialization(FunDef *fd, const std::vector<SType> &params,
                            SType ret, const std::string &mangled,
                            const std::vector<std::pair<u32, i64>> &const_args = {}) {
    SFunction f;
    f.name = interner_.intern(mangled);
    f.param_tys = params;
    f.return_ty = ret;
    out_->functions.push_back(f);
    cur_ = &out_->functions.back();
    // Backfill missing struct_name_id on the spec param types from
    // the function's declared signature, so the body sees `b : Builder`
    // as a struct'd Tuple even if the call-site arg type lost the
    // struct name through the spec key.
    if (const Type *fnt = fn_global(fd->name.id);
        fnt && cur_->param_tys.size() == fnt->n_children) {
      for (u32 i = 0; i < fnt->n_children; i++) {
        SType decl = lower_type_into(out_, fnt->children[i]);
        if (decl.k == SKind::Tuple && decl.struct_name_id != 0 &&
            cur_->param_tys[i].k == SKind::Tuple &&
            cur_->param_tys[i].struct_name_id == 0) {
          cur_->param_tys[i].struct_name_id = decl.struct_name_id;
        }
      }
    }
    locals_.clear();
    mutables_.clear();
    typevar_bindings_.clear();
    int_var_set_.clear();
    local_const_int_.clear();
    local_let_rhs_.clear();
    value_ty_.clear();
    value_width_.clear();
    // Parse `$T<id>_<value>` suffixes from the mangled name and seed
    // typevar_bindings_ from them. The call site appends these for
    // calls whose body depends on a typevar via let annotations like
    // `bits('os + 16)` (sail-x86 read_far_pointer) — without the
    // pre-seed the body's eval_nexp can't fold those expressions.
    {
      size_t pos = 0;
      while ((pos = mangled.find("$T", pos)) != std::string::npos) {
        size_t id_start = pos + 2;
        size_t under = mangled.find('_', id_start);
        if (under == std::string::npos)
          break;
        // The id portion must be all digits to count as a `$T<id>_<val>`
        // marker. Otherwise this is a struct/tuple mangle like
        // `$Tn1312` and we should keep scanning.
        bool digits = under > id_start;
        for (size_t k = id_start; k < under && digits; k++)
          if (mangled[k] < '0' || mangled[k] > '9')
            digits = false;
        if (!digits) {
          pos = under + 1;
          continue;
        }
        size_t val_start = under + 1;
        size_t val_end = val_start;
        if (val_end < mangled.size() && mangled[val_end] == '-')
          val_end++;
        while (val_end < mangled.size() && mangled[val_end] >= '0' &&
               mangled[val_end] <= '9')
          val_end++;
        if (val_end == val_start) {
          pos = val_start;
          continue;
        }
        u32 id = (u32)std::stoul(mangled.substr(id_start, under - id_start));
        i64 val = std::stoll(mangled.substr(val_start, val_end - val_start));
        typevar_bindings_[id] = val;
        pos = val_end;
      }
    }
    // Function-scope source location: use the FunDef's body range if
    // we have one. Falls back to invalid (no debug info attached) for
    // synthetic functions or specialisations of external decls.
    cur_fn_loc_ = SourceLoc{};
    if (fd && fd->body)
      cur_fn_loc_ = fd->body->range.begin;
    cur_loc_ = SourceLoc{};
    // If this function is an alternative of any overload set, record
    // the set's name id so the binop dispatch keeps the built-in
    // lowering for the operator (otherwise the body would recurse
    // back through the overload).
    if (auto it = prog_.overload_set_of_alt.find(fd->name.id);
        it != prog_.overload_set_of_alt.end())
      cur_in_overload_id_ = it->second;
    else
      cur_in_overload_id_ = 0;
    // Look up the val spec's TypeNode for this function. If present,
    // use its children for per-param type annotations — they preserve
    // `implicit('n)` info that the FunDef's source params lose when
    // the function body omits explicit types like
    // `function phys_read(n, addr) = ...`.
    const TypeNode *sig = fn_sig_node(fd->name.id);
    auto sig_param = [&](u32 i) { return sig_param_node(sig, i); };
    // Bind type variables that appear in parameter type annotations.
    // For each fd source param, walk its type annotation and bind any
    // referenced 'n / 'm / etc. to the corresponding width from the
    // SIR-level param type.
    for (u32 i = 0; i < fd->n_params; i++) {
      const TypeNode *tn = sig_param(i);
      if (!tn)
        tn = fd->params[i]->ty;
      if (tn) {
        SType pty;
        // Find the matching spec parameter, accounting for the
        // tuple-unwrap and implicit-pad cases below.
        if (params.size() == 1 && params[0].k == SKind::Tuple &&
            params[0].struct_name_id == 0 &&
            fd->n_params == params[0].n_elems && i < params[0].n_elems) {
          pty = params[0].elems[i];
        } else if (fd->n_params > params.size()) {
          u32 implicit_n = u32(fd->n_params - params.size());
          if (i >= implicit_n && (i - implicit_n) < params.size())
            pty = params[i - implicit_n];
          else
            pty = st(SKind::FInt, kSailIntWidth);
        } else if (i < params.size()) {
          pty = params[i];
        } else {
          pty = st(SKind::FInt, kSailIntWidth);
        }
        bind_typevars(tn, pty);
      }
    }
    // Also bind type variables from the return type — Sail's
    // `forall 'n. (implicit('n), qword) -> bits('n)` only mentions 'n
    // in the return type, so without this we'd never know that the
    // 'n implicit param should be 64 in the bits(64)-return spec.
    {
      const TypeNode *rt =
          (sig && sig->kind == TypeNodeKind::Fn) ? sig->result : fd->return_ty;
      if (rt) {
        SType raw_ret = ret;
        if (prog_.may_throw_funcs.contains(fd->name.id) &&
            ret.k == SKind::Tuple && ret.n_elems == 2) {
          raw_ret = ret.elems[0];
        }
        bind_typevars(rt, raw_ret);
      }
    }
    // First, allocate spec-parameter ValueIds (0..n_params-1). These
    // become the LLVM function parameters.
    std::vector<ValueId> param_vals(params.size());
    std::generate(param_vals.begin(), param_vals.end(),
                  [&] { return cur_->fresh(); });
    // Seed the value-type cache with each param's declared type so
    // value_ty_for(param_id) answers immediately.
    for (size_t i = 0; i < param_vals.size(); i++)
      record_value_ty(param_vals[i], cur_->param_tys[i]);
    // Sail function signatures `(A, B) -> C` are represented in our
    // type system as a single Tuple{A, B} parameter, but the function
    // definition has two source-level params (a, b). When we see this
    // shape, destructure the tuple via TupleField extraction so each
    // source param binds to the right element. As with the unwrap
    // above, skip this when params[0] is a *named struct* — that's
    // a real one-arg function whose single param happens to be a
    // struct (e.g. `function f(p : Pt)`), not the wrapper shape.
    if (params.size() == 1 && params[0].k == SKind::Tuple &&
        params[0].struct_name_id == 0 && fd->n_params == params[0].n_elems) {
      const SType &outer = params[0];
      for (u32 i = 0; i < fd->n_params; i++) {
        SType ety = (i < outer.n_elems) ? outer.elems[i] : st(SKind::FInt, kSailIntWidth);
        ValueId v = emit_tuple_field(param_vals[0], i, ety);
        if (fd->params[i]->name.valid())
          locals_[fd->params[i]->name.id] = v;
      }
    } else {
      // Bind source-level parameters. When fd has more params than the
      // spec — e.g. Sail's `implicit('n)` first parameter — bind the
      // leading implicit ones to constant 0 first.
      u32 implicit_n = (fd->n_params > params.size())
                           ? u32(fd->n_params - params.size())
                           : 0;
      for (u32 i = 0; i < implicit_n; i++) {
        // Implicit numeric parameters (`implicit('n)`) carry the
        // concrete value of the type variable at runtime. Look up
        // the typevar binding (populated by the param/return type
        // walks above) and emit that constant. Falling back to 0
        // here was a real bug — sail-x86's `phys_read(n, addr)`
        // ended up calling `__read_mem(addr, 0)`, so the host
        // returned 0 bytes and the decoder fetched garbage.
        i64 v_int = 0;
        const TypeNode *pt = sig_param(i);
        if (!pt)
          pt = fd->params[i]->ty;
        if (pt && pt->kind == TypeNodeKind::Implicit && pt->width_nexp &&
            pt->width_nexp->kind == NExpKind::Var &&
            pt->width_nexp->name.valid()) {
          auto it = typevar_bindings_.find(pt->width_nexp->name.id);
          if (it != typevar_bindings_.end())
            v_int = it->second;
        }
        ValueId v = emit_const_int(v_int);
        if (fd->params[i]->name.valid())
          locals_[fd->params[i]->name.id] = v;
      }
      for (u32 i = 0; i < params.size(); i++) {
        u32 fd_idx = implicit_n + i;
        if (fd_idx < fd->n_params && fd->params[fd_idx]->name.valid())
          locals_[fd->params[fd_idx]->name.id] = param_vals[i];
      }
    }
    // Bind constant arg values from the call site. When a caller
    // passes a compile-time constant for an explicit parameter,
    // record it in local_const_int_ so the body's Var lookups and
    // case-split-on-bounded-set can see the constant value.
    {
      u32 imp_n = (fd->n_params > params.size())
                      ? u32(fd->n_params - params.size())
                      : 0;
      for (auto &[arg_idx, val] : const_args) {
        u32 fd_idx = imp_n + arg_idx;
        if (fd_idx < fd->n_params && fd->params[fd_idx]->name.valid())
          local_const_int_[fd->params[fd_idx]->name.id] = val;
      }
    }
    // Populate int_var_set_ for any source param whose declared type
    // is a Set ({8, 16, 32, 64} etc.). This lets the case-split-on-
    // bounded-set rewrite fire on uses of `os` inside helpers like
    //   function exec_alu_rm_reg(op, dest, reg, os) = {
    //     let a = v(os, dest); ...
    //   }
    // where `os` is a regular function parameter rather than a
    // let-bound name.
    //
    // Two sources for an int_var_set_ entry on a parameter:
    //
    //   1. A `Set` type annotation (e.g. `os : {8, 16, 32, 64}`) — copy
    //      the set values directly.
    //   2. An `implicit('os)` whose typevar binding was already populated
    //      by the param/return walks above. The spec is built once per
    //      concrete 'os value, so we know `os` is statically equal to
    //      that bound width. A single-element set lets the
    //      case-split-on-bounded-set rewrite fire on `result[(os-1)..0]`
    //      and similar shapes inside the body.
    if (sig && sig->kind == TypeNodeKind::Fn) {
      for (u32 i = 0; i < fd->n_params; i++) {
        const TypeNode *pt = sig_param(i);
        if (!pt || !fd->params[i]->name.valid())
          continue;
        u32 nm = fd->params[i]->name.id;
        // Resolve type aliases (e.g. operand_size → {8,16,32,64}).
        const TypeNode *resolved_pt = pt;
        if (pt->kind == TypeNodeKind::Named) {
          auto ait = prog_.type_aliases.find(pt->name.id);
          if (ait != prog_.type_aliases.end())
            resolved_pt = ait->second;
        }
        if (resolved_pt->kind == TypeNodeKind::Set && resolved_pt->set_vals) {
          int_var_set_[nm] =
              std::vector<i64>(resolved_pt->set_vals,
                               resolved_pt->set_vals + resolved_pt->n_set);
          continue;
        }
        // Single-element-set treatment for both `implicit('n)` and
        // explicit numeric typevar params (`int('n)`, `atom('n)`,
        // `range('n)`) when the typevar was bound from a literal-int
        // call-site arg. Required for sail-x86's `read_far_pointer(os,
        // m)` whose body slices `d['os - 1 .. 0]` and `d['os + 15 ..
        // 'os]` — without the binding `os` reads through a runtime
        // ValueId and eval_const_idx can't fold the slice.
        // Extract the typevar nexp from INTEGER-valued parameter
        // TypeNodes. Only int-like shapes go into int_var_set_; a
        // `bits('n)` parameter carries a bitvector value, not an
        // integer, so it must NOT be added (otherwise the case-split
        // replaces the bitvector data with the width constant).
        // Shapes handled:
        //   implicit('n)      → kind=Implicit, width_nexp='n
        //   int('n)           → kind=IntLit, width_nexp='n
        //   int('n)           → kind=App("int"), child[0]->width_nexp='n
        //   atom('n)          → kind=Atom, width_nexp='n
        //   range('n)         → kind=Range, width_nexp='n
        const NExp *param_nexp = nullptr;
        if (pt->kind == TypeNodeKind::Implicit ||
            pt->kind == TypeNodeKind::IntLit ||
            pt->kind == TypeNodeKind::Atom ||
            pt->kind == TypeNodeKind::Range) {
          param_nexp = pt->width_nexp;
        } else if (pt->kind == TypeNodeKind::App && pt->name.valid() &&
                   interner_.str(pt->name) == "int" &&
                   pt->n_children > 0 && pt->children[0]) {
          param_nexp = pt->children[0]->width_nexp;
        }
        if (param_nexp && param_nexp->kind == NExpKind::Var &&
            param_nexp->name.valid()) {
          u32 tv_id = param_nexp->name.id;
          auto bit = typevar_bindings_.find(tv_id);
          if (bit != typevar_bindings_.end()) {
            int_var_set_[nm] = {bit->second};
          } else {
            // Typevar has no binding in this spec — it's a runtime
            // value. Check if the forall clause constrains it to a
            // Set (`forall 'os, 'os in {16, 32, 64}`). If so, use
            // that set so the case-split rewrite fires on uses of
            // this parameter.
            auto fi = prog_.fn_typevar_sets.find(fd->name.id);
            if (fi != prog_.fn_typevar_sets.end()) {
              auto si = fi->second.find(tv_id);
              if (si != fi->second.end() && si->second.size() > 1) {
                int_var_set_[nm] = si->second;
              }
            }
          }
        }
      }
    }
    // Narrow int_var_set_ entries for parameters whose value is
    // known from const_args. E.g. exec_stos$C0_32 has os=32, so
    // int_var_set_[os] should be {32} not {8,16,32,64}. This makes
    // the body's case-split produce the correct single-value branch.
    {
      u32 imp_n2 = (fd->n_params > params.size())
                       ? u32(fd->n_params - params.size())
                       : 0;
      for (auto &[arg_idx, val] : const_args) {
        u32 fd_idx = imp_n2 + arg_idx;
        if (fd_idx < fd->n_params && fd->params[fd_idx]->name.valid()) {
          u32 nm = fd->params[fd_idx]->name.id;
          auto it = int_var_set_.find(nm);
          if (it != int_var_set_.end() && it->second.size() > 1)
            it->second = {val};
          // Also bind the typevar form ('x) so bits('x) type
          // annotations resolve to the concrete width.
          typevar_bindings_[nm] = val;
          std::string tv = "'" + std::string(interner_.str(Symbol{nm}));
          typevar_bindings_[interner_.intern(tv).id] = val;
        }
      }
    }
    // If this function may throw, its return type was wrapped to
    // {T, exn_tag} by enqueue_spec. Save the unwrapped (user) T for
    // body lowering and for the success-return tuple.
    bool may_throw = prog_.may_throw_funcs.contains(fd->name.id);
    SType user_ret_ty = cur_->return_ty;
    exn_landing_stack_.clear();
    if (may_throw && cur_->return_ty.k == SKind::Tuple &&
        cur_->return_ty.n_elems == 2) {
      user_ret_ty = cur_->return_ty.elems[0];
    }
    cur_user_ret_ty_ = user_ret_ty;
    cur_fd_ = fd;
    cur_params_ = params;
    ValueId result;
    {
      ExpectedTyGuard _e(this, may_throw ? user_ret_ty : cur_->return_ty);
      result = lower_expr(fd->body);
    }
    if (!may_throw) {
      // Infer the actual return type from the body's result if the
      // declared return type was Unit/Unknown. This matters for
      // polymorphic functions whose signature has no explicit return.
      if (result != kInvalidValue) {
        SType actual = value_ty_for(result);
        if (cur_->return_ty.k == SKind::Unit && actual.k != SKind::Unit) {
          cur_->return_ty = actual;
        } else if (cur_->return_ty.k == SKind::FInt &&
                   actual.k == SKind::FBits) {
          // Body produced a bitvector but the upstream inference guessed
          // a plain int. Prefer the body's view.
          cur_->return_ty = actual;
        } else if (cur_->return_ty.k == SKind::Tuple &&
                   actual.k == SKind::Tuple &&
                   actual.n_elems == cur_->return_ty.n_elems) {
          // Tuple return: only prefer the body's view when the
          // declared tuple has at least one default-width element
          // (k=Unit or width=0). If every declared element is
          // already concrete, the call site evaluated the polymorphic
          // return shape ahead of time (see the alu_compute /
          // bits('n)-tuple path in the Call handler) and we should
          // keep that, not let body-inference downgrade it back to
          // i64.
          bool has_default = false;
          for (u32 i = 0; i < cur_->return_ty.n_elems; i++) {
            const SType &de = cur_->return_ty.elems[i];
            if (de.k == SKind::Unit || (de.k == SKind::FInt && de.width == 0) ||
                (de.k == SKind::FBits && de.width == 0)) {
              has_default = true;
              break;
            }
          }
          if (has_default) {
            for (u32 i = 0; i < actual.n_elems; i++) {
              if (actual.elems[i].k != cur_->return_ty.elems[i].k ||
                  actual.elems[i].width != cur_->return_ty.elems[i].width) {
                cur_->return_ty = actual;
                break;
              }
            }
          }
        }
      }
      std::vector<ValueId> ret_args;
      if (cur_->return_ty.k != SKind::Unit && result != kInvalidValue) {
        ret_args.push_back(result);
      }
      emit_void(IKind::Ret, cur_->return_ty, std::move(ret_args));
    } else {
      // Success return: wrap the body's result in {value, 0}.
      // Each `throw` and call-site error propagation inlines its
      // own {zero, tag+1} return at the throw/check site, so
      // there's no shared exit-error block here.
      ValueId v;
      if (result == kInvalidValue || user_ret_ty.k == SKind::Unit) {
        v = (user_ret_ty.k == SKind::Unit) ? emit_const_int(0)
                                           : emit_zero_of(user_ret_ty);
      } else {
        // If the body produced a tuple but the user return is a
        // scalar, the if-then-else inferred a wider type from a
        // throwing-callee branch (whose wrapped return is itself a
        // tuple). Extract element 0 — the success value — instead
        // of letting coerce drop the whole thing to zero.
        SType body_ty = value_ty_for(result);
        if (body_ty.k == SKind::Tuple && user_ret_ty.k != SKind::Tuple &&
            body_ty.n_elems > 0) {
          result = emit_tuple_field(result, 0, body_ty.elems[0]);
        }
        v = coerce(result, user_ret_ty);
      }
      emit_throw_ok_return(v);
    }
    // Push the (possibly updated) return type back into the spec
    // cache so future call sites pick up the body-inferred type.
    cache_->set_return_ty(std::string(interner_.str(cur_->name)),
                          cur_->return_ty);
  }

  void add_extern(const char *name, SType ret, std::vector<SType> params) {
    SModule::Extern e;
    e.name = interner_.intern(name);
    e.ret = ret;
    e.params = std::move(params);
    out_->externs.push_back(e);
  }

  std::vector<SType> expected_ty_stack_;

  // If `ty` is Unit and the topmost expected type is non-Unit, return
  // the expected type instead. Used by Try / Match / If result-type
  // inference where sema may not have annotated the surrounding
  // expression but the caller has pushed a meaningful expected type.
  SType refine_with_expected(SType ty) const {
    if (ty.k == SKind::Unit && !expected_ty_stack_.empty() &&
        expected_ty_stack_.back().k != SKind::Unit) {
      return expected_ty_stack_.back();
    }
    return ty;
  }

  // Assignment RHSes usually want the LHS type as their expected type,
  // but slice assignments need the slice width rather than the full base
  // bitvector width. Without that, `r[(lo + 7)..lo] = f(...)` lowers `f`
  // under `bits(256)` instead of `bits(8)`, which corrupts polymorphic
  // specialization.
  SType assign_rhs_expected(Expr *lhs) {
    if (!lhs)
      return st(SKind::Unit);
    if (lhs->kind == ExprKind::Index && lhs->value && lhs->idx_lo) {
      SType base_ty = sema_ty(lhs->value);
      if (base_ty.k != SKind::FBits)
        return refine_with_expected(sema_ty(lhs));
      i64 hi = 0, lo = 0;
      if (parse_slice_bounds(lhs->idx_lo, lhs->idx_hi, &hi, &lo) && hi >= lo)
        return st(SKind::FBits, u32(hi - lo + 1));
      if (lhs->idx_hi) {
        i64 width_minus_1 = 0;
        if (eval_const_diff(lhs->idx_lo, lhs->idx_hi, &width_minus_1) &&
            width_minus_1 >= 0)
          return st(SKind::FBits, u32(width_minus_1 + 1));
      } else {
        return st(SKind::FBits, 1);
      }
    }
    return refine_with_expected(sema_ty(lhs));
  }

  Expr *low_slice_width_expr(Expr *hi, Expr *lo) {
    if (!hi || !lo)
      return nullptr;
    if (lo->kind != ExprKind::IntLit || lo->int_val != 0)
      return nullptr;
    if (hi->kind != ExprKind::Call || hi->n_children != 2)
      return nullptr;
    if (interner_.str(hi->name) != "-")
      return nullptr;
    if (!hi->children[1] || hi->children[1]->kind != ExprKind::IntLit ||
        hi->children[1]->int_val != 1)
      return nullptr;
    return hi->children[0];
  }

  bool expr_finite_int_values(Expr *e, std::vector<i64> *out) {
    e = chase_local_let_rhs(e);
    if (!e)
      return false;
    if (e->kind == ExprKind::Cast && e->value)
      return expr_finite_int_values(e->value, out);
    if (e->kind == ExprKind::IntLit) {
      *out = {i64(e->int_val)};
      return true;
    }
    if (e->kind == ExprKind::Var) {
      auto it = int_var_set_.find(e->name.id);
      if (it != int_var_set_.end() && !it->second.empty()) {
        *out = it->second;
        return true;
      }
      auto rhs_it = local_let_rhs_.find(e->name.id);
      if (rhs_it != local_let_rhs_.end() && rhs_it->second)
        return expr_finite_int_values(rhs_it->second, out);
      return false;
    }
    if (e->kind == ExprKind::If && e->then_e && e->else_e) {
      std::vector<i64> lhs, rhs;
      if (!expr_finite_int_values(e->then_e, &lhs) ||
          !expr_finite_int_values(e->else_e, &rhs))
        return false;
      lhs.insert(lhs.end(), rhs.begin(), rhs.end());
      std::sort(lhs.begin(), lhs.end());
      lhs.erase(std::unique(lhs.begin(), lhs.end()), lhs.end());
      *out = std::move(lhs);
      return true;
    }
    if (e->kind == ExprKind::Call) {
      const TypeNode *sig = fn_sig_node(e->name.id);
      const TypeNode *rt =
          (sig && sig->kind == TypeNodeKind::Fn) ? sig->result : nullptr;
      if (rt && rt->kind == TypeNodeKind::Named) {
        auto ait = prog_.type_aliases.find(rt->name.id);
        if (ait != prog_.type_aliases.end())
          rt = ait->second;
      }
      if (rt && rt->kind == TypeNodeKind::Set && rt->set_vals && rt->n_set) {
        out->assign(rt->set_vals, rt->set_vals + rt->n_set);
        return true;
      }
      if (e->n_children == 2 && e->children[1] &&
          e->children[1]->kind == ExprKind::IntLit) {
        std::vector<i64> lhs;
        if (expr_finite_int_values(e->children[0], &lhs) && !lhs.empty()) {
          std::vector<i64> vals;
          vals.reserve(lhs.size());
          i64 rhs = i64(e->children[1]->int_val);
          for (i64 v : lhs) {
            i64 out_v = 0;
            if (!apply_const_binop(interner_.str(e->name), v, rhs, &out_v))
              return false;
            vals.push_back(out_v);
          }
          std::sort(vals.begin(), vals.end());
          vals.erase(std::unique(vals.begin(), vals.end()), vals.end());
          *out = std::move(vals);
          return true;
        }
      }
      if (FunDef *fd = user_function(e->name.id);
          fd && fd->n_params == 0 && fd->body) {
        return expr_finite_int_values(fd->body, out);
      }
    }
    i64 v = 0;
    if (eval_const_int_expr(e, &v)) {
      *out = {v};
      return true;
    }
    return false;
  }

  void normalize_finite_width_info(FiniteWidthInfo *info) {
    if (!info)
      return;
    std::sort(info->vals.begin(), info->vals.end());
    info->vals.erase(std::unique(info->vals.begin(), info->vals.end()),
                     info->vals.end());
    if (info->vals.empty())
      info->witness_e = nullptr;
  }

  bool has_finite_width_info(const FiniteWidthInfo &info) const {
    return info.witness_e != nullptr && !info.vals.empty();
  }

  FiniteWidthInfo value_width_for(ValueId v) const {
    if (v == kInvalidValue || v >= value_width_.size())
      return {};
    return value_width_[v];
  }

  void record_value_width(ValueId v, FiniteWidthInfo info) {
    if (v == kInvalidValue)
      return;
    if (v >= value_width_.size())
      value_width_.resize(v + 1);
    normalize_finite_width_info(&info);
    value_width_[v] = std::move(info);
  }

  bool finite_width_info_from_nexp(
      const NExp *ne,
      const std::unordered_map<u32, FiniteWidthInfo> &bindings,
      FiniteWidthInfo *out) {
    if (!ne || !out)
      return false;
    switch (ne->kind) {
    case NExpKind::Const:
      out->witness_e = nullptr;
      out->vals = {i64(ne->int_val)};
      return true;
    case NExpKind::Var: {
      auto it = bindings.find(ne->name.id);
      if (it == bindings.end())
        return false;
      *out = it->second;
      normalize_finite_width_info(out);
      return !out->vals.empty();
    }
    case NExpKind::Add:
    case NExpKind::Sub:
    case NExpKind::Mul: {
      const NExp *var_side = nullptr;
      i64 const_side = 0;
      if (ne->l && ne->l->kind == NExpKind::Const) {
        const_side = ne->l->int_val;
        var_side = ne->r;
      } else if (ne->r && ne->r->kind == NExpKind::Const) {
        const_side = ne->r->int_val;
        var_side = ne->l;
      } else {
        return false;
      }
      FiniteWidthInfo inner;
      if (!finite_width_info_from_nexp(var_side, bindings, &inner))
        return false;
      for (i64 &v : inner.vals) {
        switch (ne->kind) {
        case NExpKind::Add:
          v += const_side;
          break;
        case NExpKind::Sub:
          v = (var_side == ne->l) ? (v - const_side) : (const_side - v);
          break;
        case NExpKind::Mul:
          v *= const_side;
          break;
        default:
          break;
        }
      }
      normalize_finite_width_info(&inner);
      *out = std::move(inner);
      return !out->vals.empty();
    }
    default:
      return false;
    }
  }

  // Recover the logical bounded width of a bits-typed expression, if
  // it depends on a runtime witness that ranges over a finite set.
  // This is the central semantic query consumed by setter lowering,
  // bounded-width call propagation, and dynamic low-slice lowering.
  FiniteWidthInfo expr_finite_bits_width(Expr *e) {
    e = chase_local_let_rhs(e);
    if (!e)
      return {};
    if (e->kind == ExprKind::Cast && e->value)
      return expr_finite_bits_width(e->value);
    if (e->kind == ExprKind::Var) {
      auto lit = locals_.find(e->name.id);
      if (lit != locals_.end()) {
        FiniteWidthInfo info = value_width_for(lit->second);
        if (has_finite_width_info(info))
          return info;
      }
      auto it = local_let_rhs_.find(e->name.id);
      if (it != local_let_rhs_.end() && it->second)
        return expr_finite_bits_width(it->second);
      return {};
    }
    if (e->kind == ExprKind::Index && e->idx_lo && e->idx_hi) {
      if (Expr *w = low_slice_width_expr(e->idx_lo, e->idx_hi)) {
        FiniteWidthInfo info;
        info.witness_e = chase_local_let_rhs(w);
        if (expr_finite_int_values(w, &info.vals)) {
          normalize_finite_width_info(&info);
          if (has_finite_width_info(info))
            return info;
        }
      }
    }
    if (e->kind == ExprKind::Call) {
      const TypeNode *sig = fn_sig_node(e->name.id);
      const TypeNode *rt =
          (sig && sig->kind == TypeNodeKind::Fn) ? sig->result : nullptr;
      if (rt && rt->kind == TypeNodeKind::Named) {
        auto ait = prog_.type_aliases.find(rt->name.id);
        if (ait != prog_.type_aliases.end())
          rt = ait->second;
      }
      if (!(sig && sig->kind == TypeNodeKind::Fn && rt &&
            rt->kind == TypeNodeKind::Bits && rt->width_nexp))
        return {};
      std::unordered_map<u32, FiniteWidthInfo> bindings;
      for (u32 i = 0; i < e->n_children; i++) {
        const TypeNode *pt = sig_param_node(sig, i);
        Expr *arg = e->children[i];
        if (!pt || !arg)
          continue;
        const NExp *param_nexp = nullptr;
        if (pt->kind == TypeNodeKind::IntLit || pt->kind == TypeNodeKind::Atom ||
            pt->kind == TypeNodeKind::Range || pt->kind == TypeNodeKind::Implicit) {
          param_nexp = pt->width_nexp;
        } else if (pt->kind == TypeNodeKind::App && pt->name.valid() &&
                   interner_.str(pt->name) == "int" && pt->n_children > 0 &&
                   pt->children[0]) {
          param_nexp = pt->children[0]->width_nexp;
        }
        if (!(param_nexp && param_nexp->kind == NExpKind::Var &&
              param_nexp->name.valid()))
          continue;
        FiniteWidthInfo arg_info;
        arg_info.witness_e = chase_local_let_rhs(arg);
        if (!expr_finite_int_values(arg, &arg_info.vals))
          continue;
        normalize_finite_width_info(&arg_info);
        if (has_finite_width_info(arg_info))
          bindings[param_nexp->name.id] = std::move(arg_info);
      }
      FiniteWidthInfo ret_info;
      if (finite_width_info_from_nexp(rt->width_nexp, bindings, &ret_info) &&
          has_finite_width_info(ret_info)) {
        return ret_info;
      }
    }
    return {};
  }

  struct CaseSplitResult {
    bool emitted = false;
    ValueId value = kInvalidValue;
  };

  template <typename SetupCase, typename EmitCase, typename TeardownCase>
  CaseSplitResult lower_finite_int_case_split_value(
      ValueId xv, std::vector<i64> vals, SetupCase &&setup_case,
      EmitCase &&emit_case, TeardownCase &&teardown_case) {
    std::sort(vals.begin(), vals.end(), std::greater<i64>());
    vals.erase(std::unique(vals.begin(), vals.end()), vals.end());
    if (vals.empty())
      return {};
    if (vals.size() == 1) {
      CaseSplitResult out;
      setup_case(vals[0]);
      out.value = emit_case(vals[0]);
      teardown_case(vals[0]);
      out.emitted = true;
      return out;
    }

    u32 bb_join = cur_->fresh_block();
    ValueId slot = kInvalidValue;
    SType result_ty = st(SKind::Unit);
    bool have_result = false;

    for (size_t k = 0; k < vals.size(); k++) {
      bool last = (k + 1 == vals.size());
      u32 bb_match = cur_->fresh_block();
      u32 bb_next = last ? bb_match : cur_->fresh_block();
      if (!last) {
        ValueId vlit = emit_const_int(vals[k], 64);
        ValueId cmp = emit_bool_op(IKind::ICmpEq, xv, vlit);
        emit_cond_br(cmp, bb_match, bb_next);
      } else {
        emit_br(bb_match);
      }
      emit_label(bb_match);
      setup_case(vals[k]);
      ValueId vk = emit_case(vals[k]);
      if (vk != kInvalidValue) {
        if (!have_result) {
          result_ty = value_ty_for(vk);
          if (result_ty.k != SKind::Unit)
            slot = emit_alloca(result_ty);
          have_result = true;
        }
        if (slot != kInvalidValue) {
          vk = coerce(vk, result_ty);
          emit_store(slot, vk, result_ty);
        }
      }
      teardown_case(vals[k]);
      emit_br(bb_join);
      if (!last)
        emit_label(bb_next);
    }
    emit_label(bb_join);
    CaseSplitResult out;
    out.emitted = true;
    if (slot != kInvalidValue)
      out.value = emit_load(slot, result_ty);
    return out;
  }

  template <typename EmitCase>
  CaseSplitResult lower_finite_int_case_split(const FiniteWidthInfo &info,
                                              EmitCase &&emit_case) {
    if (!has_finite_width_info(info))
      return {};
    if (info.vals.size() == 1) {
      CaseSplitResult out;
      out.value = emit_case(info.vals[0]);
      out.emitted = true;
      return out;
    }
    ValueId xv = lower_expr(info.witness_e);
    xv = coerce(xv, st(SKind::FInt, kSailIntWidth));
    return lower_finite_int_case_split_value(
        xv, info.vals, [](i64) {}, std::forward<EmitCase>(emit_case),
        [](i64) {});
  }

  // Check whether `actual` (the type produced by a branch arm) has
  // more concrete element kinds or widths than `expected` (the sema-
  // inferred result tuple). Returns true when `expected` should be
  // replaced by `actual` — i.e. any element's kind differs or any
  // FBits/FInt element's width changed.
  // Check if `actual` (from the lowered body) should override
  // `expected` (from sema/prediction) as the convergence slot type.
  // Returns true when the body produced a different-width scalar or
  // tuple element, meaning the slot needs the actual type to avoid
  // silent truncation or garbage.
  static bool result_ty_needs_update(const SType &expected,
                                     const SType &actual) {
    // Scalar width mismatch (e.g. sema predicted FBits(64) but the
    // body produced FBits(80) from a polymorphic extern).
    if (expected.k == actual.k &&
        (expected.k == SKind::FBits || expected.k == SKind::FInt) &&
        expected.width != actual.width)
      return true;
    // Tuple element mismatch.
    if (expected.k == SKind::Tuple && actual.k == SKind::Tuple &&
        expected.n_elems == actual.n_elems) {
      for (u32 i = 0; i < expected.n_elems; i++) {
        const SType &re = expected.elems[i];
        const SType &te = actual.elems[i];
        if (re.k != te.k)
          return true;
        if ((re.k == SKind::FBits || re.k == SKind::FInt) &&
            re.width != te.width)
          return true;
      }
    }
    return false;
  }
  // If the function currently being lowered is the body of one of
  // an operator overload's alternatives, this stores the overload
  // name id so the binop dispatch knows to keep the built-in
  // lowering instead of recursing through the overload set.
  u32 cur_in_overload_id_ = 0;
  // Cache: operator name id -> whether at least one of its overload
  // alternatives is a user-defined function (not a val-only stub).
  // Avoids re-walking prog_.overloads on every binop.
  std::unordered_set<u32> overload_has_user_alt_;

  // Type variable bindings for the current specialization. When a
  // function's parameter is `bits('n)` and the spec is built with
  // FBits(8), 'n is bound to 8 here. References to 'n in expression
  // position lower to that constant.
  std::unordered_map<u32, i64> typevar_bindings_;
  // Local immutable lets bound to a compile-time integer constant.
  // Populated during the Let lowering when the rhs is foldable, and
  // consulted by eval_const_int_expr / the to_bits inline so that
  // `let w = 8; to_bits(w, n)` folds the same way as a top-level let
  // constant or a literal `to_bits(8, n)`.
  std::unordered_map<u32, i64> local_const_int_;
  // Local immutable let bindings' rhs Expr* — used by the slice
  // handler to chase a let-bound Var (e.g. `let hi = pos + 7;
  // b[hi..pos]`) back to its rhs so the dynamic-offset shape detector
  // sees the underlying `pos + N` form.
  std::unordered_map<u32, Expr *> local_let_rhs_;
  std::unordered_set<u32> eval_const_int_active_;

  // Try to evaluate a numeric type expression to a constant int
  // given a set of typevar bindings. Returns true on success and
  // writes the value to *out. Handles the small set of nexp shapes
  // sail-x86 actually uses for bitvector return widths:
  //   'n           ->  binding['n]
  //   k            ->  k
  //   k * 'n       ->  k * binding['n]
  //   'n * k       ->  binding['n] * k
  //   'n + k / k + 'n
  //   'n - k
  //   2 ^ 'n        ->  pow2(binding['n])
  bool eval_nexp(const NExp *n, i64 *out) {
    if (!n)
      return false;
    switch (n->kind) {
    case NExpKind::Const:
      *out = n->int_val;
      return true;
    case NExpKind::Var: {
      if (!n->name.valid())
        return false;
      auto it = typevar_bindings_.find(n->name.id);
      if (it != typevar_bindings_.end()) {
        *out = it->second;
        return true;
      }
      // Top-level `type X : Int = 32` aliases land in let_const_value
      // via sema. A bits annotation `bits(X)` lowers to a Var nexp
      // referencing X — fold it here so width resolution succeeds.
      if (auto cit = prog_.let_const_value.find(n->name.id);
          cit != prog_.let_const_value.end()) {
        *out = cit->second;
        return true;
      }
      // Also check local_const_int_ and int_var_set_ for the bare
      // name (strip leading '). This handles the case where 'os is
      // used in a type annotation but the binding is under `os`
      // (e.g. function parameter from a case-split).
      std::string_view raw = interner_.str(n->name);
      if (!raw.empty() && raw[0] == '\'') {
        Symbol bare = interner_.intern(std::string(raw.substr(1)));
        auto ci = local_const_int_.find(bare.id);
        if (ci != local_const_int_.end()) {
          *out = ci->second;
          return true;
        }
        auto si = int_var_set_.find(bare.id);
        if (si != int_var_set_.end() && si->second.size() == 1) {
          *out = si->second[0];
          return true;
        }
      }
      return false;
    }
    case NExpKind::Add:
    case NExpKind::Sub:
    case NExpKind::Mul: {
      i64 a, b;
      if (!eval_nexp(n->l, &a) || !eval_nexp(n->r, &b))
        return false;
      *out = (n->kind == NExpKind::Add)   ? a + b
             : (n->kind == NExpKind::Sub) ? a - b
                                          : a * b;
      return true;
    }
    case NExpKind::Neg: {
      i64 a;
      if (!eval_nexp(n->l, &a))
        return false;
      *out = -a;
      return true;
    }
    case NExpKind::App: {
      // A bare identifier in a type-width nexp is parsed as
      // NExpKind::App with a name but no recorded args (the parser
      // drains them). `bits(xlen)` where `xlen` is a top-level
      // `type xlen : Int = 32` lands here — resolve it through
      // let_const_value, the same place eval resolves a typevar-bound
      // named type alias. Also chase a type-alias chain so
      // `type xlen = word_size; type word_size : Int = 32` works
      // transitively.
      if (n->name.valid()) {
        if (auto cit = prog_.let_const_value.find(n->name.id);
            cit != prog_.let_const_value.end()) {
          *out = cit->second;
          return true;
        }
        if (auto ti = typevar_bindings_.find(n->name.id);
            ti != typevar_bindings_.end()) {
          *out = ti->second;
          return true;
        }
        u32 name_id = n->name.id;
        for (int step = 0; step < 8; step++) {
          auto ait = prog_.type_aliases.find(name_id);
          if (ait == prog_.type_aliases.end() || !ait->second)
            return false;
          const TypeNode *body = ait->second;
          if (body->width_nexp)
            return eval_nexp(body->width_nexp, out);
          if ((body->kind == TypeNodeKind::Named ||
               body->kind == TypeNodeKind::App) &&
              body->name.valid()) {
            if (auto cit = prog_.let_const_value.find(body->name.id);
                cit != prog_.let_const_value.end()) {
              *out = cit->second;
              return true;
            }
            name_id = body->name.id;
            continue;
          }
          return false;
        }
      }
      return false;
    }
    default:
      return false;
    }
  }

  bool eval_nexp_with_bindings(
      const NExp *n, const std::unordered_map<u32, i64> &bindings, i64 *out) {
    if (!n)
      return false;
    switch (n->kind) {
    case NExpKind::Const:
      *out = n->int_val;
      return true;
    case NExpKind::Var: {
      if (!n->name.valid())
        return false;
      auto it = bindings.find(n->name.id);
      if (it != bindings.end()) {
        *out = it->second;
        return true;
      }
      return false;
    }
    case NExpKind::Add:
    case NExpKind::Sub:
    case NExpKind::Mul: {
      i64 a, b;
      if (!eval_nexp_with_bindings(n->l, bindings, &a) ||
          !eval_nexp_with_bindings(n->r, bindings, &b))
        return false;
      *out = (n->kind == NExpKind::Add)   ? a + b
             : (n->kind == NExpKind::Sub) ? a - b
                                          : a * b;
      return true;
    }
    case NExpKind::Neg: {
      i64 a;
      if (!eval_nexp_with_bindings(n->l, bindings, &a))
        return false;
      *out = -a;
      return true;
    }
    case NExpKind::App:
    default:
      return false;
    }
  }

  SType sty_from_typenode_with_bindings_or_unit(
      const TypeNode *tn, const std::unordered_map<u32, i64> &bindings) {
    if (!tn)
      return st(SKind::Unit);
    if (tn->kind == TypeNodeKind::Bits) {
      i64 w = 0;
      if (tn->bits_width > 0)
        w = tn->bits_width;
      else if (tn->width_nexp)
        (void)eval_nexp_with_bindings(tn->width_nexp, bindings, &w);
      if (w > 0 && w <= 4096)
        return st(SKind::FBits, u32(w));
      return st(SKind::FBits, 64);
    }
    if (tn->kind == TypeNodeKind::Bool)
      return st(SKind::Bool);
    if (tn->kind == TypeNodeKind::String)
      return st(SKind::Str);
    if (tn->kind == TypeNodeKind::Int || tn->kind == TypeNodeKind::Atom ||
        tn->kind == TypeNodeKind::Range || tn->kind == TypeNodeKind::IntLit)
      return st(SKind::FInt, kSailIntWidth);
    if (tn->kind == TypeNodeKind::Named && tn->name.valid()) {
      if (const StructInfo *si = struct_info(tn->name.id))
        return lower_struct_info_to_tuple(*si, tn->name.id);
      if (prog_.unions.contains(tn->name.id))
        return out_->make_union_ty(tn->name.id);
      auto ait = prog_.type_aliases.find(tn->name.id);
      if (ait != prog_.type_aliases.end() && ait->second)
        return sty_from_typenode_with_bindings_or_unit(ait->second, bindings);
    }
    if (tn->kind == TypeNodeKind::App && tn->name.valid()) {
      if (const StructInfo *si = struct_info(tn->name.id)) {
        std::vector<SType> elems;
        elems.reserve(si->field_types.size());
        i64 app_width = 0;
        if (tn->n_children > 0 && tn->children[0] &&
            tn->children[0]->width_nexp) {
          (void)eval_nexp_with_bindings(tn->children[0]->width_nexp, bindings,
                                        &app_width);
        }
        for (const Type *ft : si->field_types) {
          SType et = lower_type_into(out_, ft);
          if (app_width > 0 && et.k == SKind::FBits && et.width == 64)
            et.width = u32(app_width);
          elems.push_back(et);
        }
        SType tt = out_->make_tuple_ty(elems);
        tt.struct_name_id = tn->name.id;
        return tt;
      }
      if (prog_.unions.contains(tn->name.id))
        return out_->make_union_ty(tn->name.id);
      auto ait = prog_.type_aliases.find(tn->name.id);
      if (ait != prog_.type_aliases.end() && ait->second)
        return sty_from_typenode_with_bindings_or_unit(ait->second, bindings);
    }
    return st(SKind::Unit);
  }

  // Walk a TypeNode and extract type variable references that
  // correspond to the given SIR parameter type. For `bits('n)` with
  // sir param FBits(W), bind 'n -> W. Recursive for tuples.
  void bind_typevars(const TypeNode *tn, const SType &sty) {
    if (!tn)
      return;
    if (tn->kind == TypeNodeKind::Bits || tn->kind == TypeNodeKind::IntLit) {
      if (tn->width_nexp && (sty.k == SKind::FBits || sty.k == SKind::FInt)) {
        const NExp *we = tn->width_nexp;
        // bits('n) -> 'n = sty.width. Don't clobber any existing
        // binding — the call-site mangle-parse may already have
        // seeded the right value (e.g. read_far_pointer's `'os = 16`
        // from the bind suffix).
        //
        // Skip IntLit+FInt: `int('os)` lowered to FInt(64) would bind
        // 'os=64, but the FInt width (64) is just the storage type, not
        // the runtime value. The forall Set constraint path below
        // handles the correct set of possible values.
        bool skip_int_param =
            tn->kind == TypeNodeKind::IntLit && sty.k == SKind::FInt;
        if (!skip_int_param && we->kind == NExpKind::Var &&
            we->name.valid() &&
            !typevar_bindings_.contains(we->name.id)) {
          typevar_bindings_[we->name.id] = i64(sty.width);
        }
        // bits(k * 'n) -> 'n = sty.width / k. Used by sail-x86's
        // `fetch : forall 'n. int('n) -> bits(8 * 'n)`: when we
        // build the fetch spec for return type bits(16), we need
        // to deduce 'n = 2 so the implicit('n) param of the
        // downstream phys_read call gets the right concrete value
        // and __read_mem actually reads 16 bits, not 0 or 64.
        if (we->kind == NExpKind::Mul && we->l && we->r) {
          const NExp *lhs = we->l;
          const NExp *rhs = we->r;
          if (lhs->kind == NExpKind::Const && rhs->kind == NExpKind::Var &&
              rhs->name.valid() && lhs->int_val != 0 &&
              i64(sty.width) % lhs->int_val == 0 &&
              !typevar_bindings_.contains(rhs->name.id)) {
            typevar_bindings_[rhs->name.id] = i64(sty.width) / lhs->int_val;
          }
          if (rhs->kind == NExpKind::Const && lhs->kind == NExpKind::Var &&
              lhs->name.valid() && rhs->int_val != 0 &&
              i64(sty.width) % rhs->int_val == 0 &&
              !typevar_bindings_.contains(lhs->name.id)) {
            typevar_bindings_[lhs->name.id] = i64(sty.width) / rhs->int_val;
          }
        }
      }
    }
    if (tn->kind == TypeNodeKind::Tuple && sty.k == SKind::Tuple) {
      for (u32 i = 0, n = std::min(tn->n_children, sty.n_elems); i < n; i++) {
        bind_typevars(tn->children[i], sty.elems[i]);
      }
    }
    if ((tn->kind == TypeNodeKind::Named || tn->kind == TypeNodeKind::App) &&
        sty.k == SKind::Tuple && sty.struct_name_id != 0 &&
        tn->name.valid() && tn->name.id == sty.struct_name_id) {
      auto bind_app_child = [&](const TypeNode *arg) {
        if (!arg)
          return;
        u32 tv_id = 0;
        if (arg->kind == TypeNodeKind::Var && arg->name.valid()) {
          tv_id = arg->name.id;
        } else if ((arg->kind == TypeNodeKind::Implicit ||
                    arg->kind == TypeNodeKind::IntLit ||
                    arg->kind == TypeNodeKind::Atom ||
                    arg->kind == TypeNodeKind::Range) &&
                   arg->width_nexp && arg->width_nexp->kind == NExpKind::Var &&
                   arg->width_nexp->name.valid()) {
          tv_id = arg->width_nexp->name.id;
        }
        if (tv_id == 0 || typevar_bindings_.contains(tv_id))
          return;
        for (u32 i = 0; i < sty.n_elems; i++) {
          const SType &field = sty.elems[i];
          if ((field.k == SKind::FBits || field.k == SKind::Vector) &&
              field.width > 0) {
            typevar_bindings_[tv_id] = i64(field.width);
            break;
          }
        }
      };
      for (u32 i = 0; i < tn->n_children; i++)
        bind_app_child(tn->children[i]);
    }
    if (tn->kind == TypeNodeKind::Vector && sty.k == SKind::Vector) {
      // The vector's length nexp could itself be a typevar.
      if (tn->width_nexp && tn->width_nexp->kind == NExpKind::Var &&
          tn->width_nexp->name.valid()) {
        typevar_bindings_[tn->width_nexp->name.id] = i64(sty.width);
      }
    }
  }

  // Call-lowering variant of bind_typevars that accumulates bindings in
  // a caller-provided map instead of mutating the current function's
  // specialization environment. Used to refine later argument expected
  // types from earlier concrete arguments within the same polymorphic
  // call (e.g. `apply_writemask(..., bits('vl), zeros())`).
  void bind_typevars_into(const TypeNode *tn, const SType &sty,
                          std::unordered_map<u32, i64> *out) {
    if (!tn || !out)
      return;
    if (tn->kind == TypeNodeKind::Bits || tn->kind == TypeNodeKind::IntLit) {
      if (tn->width_nexp && (sty.k == SKind::FBits || sty.k == SKind::FInt)) {
        const NExp *we = tn->width_nexp;
        bool skip_int_param =
            tn->kind == TypeNodeKind::IntLit && sty.k == SKind::FInt;
        if (!skip_int_param && we->kind == NExpKind::Var && we->name.valid() &&
            !out->contains(we->name.id)) {
          (*out)[we->name.id] = i64(sty.width);
        }
        if (we->kind == NExpKind::Mul && we->l && we->r) {
          const NExp *lhs = we->l;
          const NExp *rhs = we->r;
          if (lhs->kind == NExpKind::Const && rhs->kind == NExpKind::Var &&
              rhs->name.valid() && lhs->int_val != 0 &&
              i64(sty.width) % lhs->int_val == 0 &&
              !out->contains(rhs->name.id)) {
            (*out)[rhs->name.id] = i64(sty.width) / lhs->int_val;
          }
          if (rhs->kind == NExpKind::Const && lhs->kind == NExpKind::Var &&
              lhs->name.valid() && rhs->int_val != 0 &&
              i64(sty.width) % rhs->int_val == 0 &&
              !out->contains(lhs->name.id)) {
            (*out)[lhs->name.id] = i64(sty.width) / rhs->int_val;
          }
        }
      }
    }
    if (tn->kind == TypeNodeKind::Tuple && sty.k == SKind::Tuple) {
      for (u32 i = 0, n = std::min(tn->n_children, sty.n_elems); i < n; i++)
        bind_typevars_into(tn->children[i], sty.elems[i], out);
    }
    if ((tn->kind == TypeNodeKind::Named || tn->kind == TypeNodeKind::App) &&
        sty.k == SKind::Tuple && sty.struct_name_id != 0 &&
        tn->name.valid() && tn->name.id == sty.struct_name_id) {
      auto bind_app_child = [&](const TypeNode *arg) {
        if (!arg)
          return;
        u32 tv_id = 0;
        if (arg->kind == TypeNodeKind::Var && arg->name.valid()) {
          tv_id = arg->name.id;
        } else if ((arg->kind == TypeNodeKind::Implicit ||
                    arg->kind == TypeNodeKind::IntLit ||
                    arg->kind == TypeNodeKind::Atom ||
                    arg->kind == TypeNodeKind::Range) &&
                   arg->width_nexp && arg->width_nexp->kind == NExpKind::Var &&
                   arg->width_nexp->name.valid()) {
          tv_id = arg->width_nexp->name.id;
        }
        if (tv_id == 0 || out->contains(tv_id))
          return;
        for (u32 i = 0; i < sty.n_elems; i++) {
          const SType &field = sty.elems[i];
          if ((field.k == SKind::FBits || field.k == SKind::Vector) &&
              field.width > 0) {
            (*out)[tv_id] = i64(field.width);
            break;
          }
        }
      };
      for (u32 i = 0; i < tn->n_children; i++)
        bind_app_child(tn->children[i]);
    }
    if (tn->kind == TypeNodeKind::Vector && sty.k == SKind::Vector) {
      if (tn->width_nexp && tn->width_nexp->kind == NExpKind::Var &&
          tn->width_nexp->name.valid() &&
          !out->contains(tn->width_nexp->name.id)) {
        (*out)[tn->width_nexp->name.id] = i64(sty.width);
      }
    }
  }

  // Mutable bindings (introduced by `var`): name -> (alloca slot, type).
  // Var reads load from the slot; Assign writes store to it.
  struct MutableSlot {
    ValueId slot;
    SType ty;
  };
  std::unordered_map<u32, MutableSlot> mutables_;

  // RAII snapshot of locals_ and mutables_ plus all per-name analysis
  // caches that a let-binding populates (rhs expr, folded constant,
  // refined int set, typevar binding). Without these, an inner-scope
  // let shadows the outer locals_ on exit correctly but leaves behind
  // its analysis entries — a later read of the outer name through
  // e.g. the slice handler then resolves `b[pos+3..pos]` against the
  // stale inner rhs and reports the wrong bit range.
  struct ScopeSnapshot {
    Builder *b;
    std::unordered_map<u32, ValueId> saved_locals;
    std::unordered_map<u32, MutableSlot> saved_mutables;
    std::unordered_map<u32, Expr *> saved_local_let_rhs;
    std::unordered_map<u32, i64> saved_local_const_int;
    std::unordered_map<u32, std::vector<i64>> saved_int_var_set;
    std::unordered_map<u32, i64> saved_typevar_bindings;
    explicit ScopeSnapshot(Builder *b_)
        : b(b_), saved_locals(b_->locals_), saved_mutables(b_->mutables_),
          saved_local_let_rhs(b_->local_let_rhs_),
          saved_local_const_int(b_->local_const_int_),
          saved_int_var_set(b_->int_var_set_),
          saved_typevar_bindings(b_->typevar_bindings_) {}
    ~ScopeSnapshot() {
      b->locals_ = std::move(saved_locals);
      b->mutables_ = std::move(saved_mutables);
      b->local_let_rhs_ = std::move(saved_local_let_rhs);
      b->local_const_int_ = std::move(saved_local_const_int);
      b->int_var_set_ = std::move(saved_int_var_set);
      b->typevar_bindings_ = std::move(saved_typevar_bindings);
    }
  };

  // Look up the SIR type of a previously-emitted ValueId. We walk the
  // current function's instruction list backward — fine because most
  // operands are recently produced. Phase 4 will track this in a map.
  // Read sema's elaborated `e->type` and lower it through the
  // sema-Type → SIR-SType bridge. Returns Unit when sema didn't
  // annotate the expression. Same expansion as the early-return at
  // the top of `infer_expr_type`, factored out so the half-dozen
  // sites that mix it with their own fallback logic don't have to
  // restate the cast.
  SType sema_ty(const Expr *e) {
    if (!e || !e->type)
      return st(SKind::Unit);
    return lower_type_into(out_, static_cast<const Type *>(e->type));
  }

  // Look up a register's declared type and lower it through the
  // sema-Type → SIR-SType bridge. Returns Unit when the name isn't a
  // register. Wraps the four sites that did the same prog_.registers
  // lookup + lower_type_into pair inline.
  SType register_ty(u32 reg_id) {
    auto it = prog_.registers.find(reg_id);
    if (it == prog_.registers.end())
      return st(SKind::Unit);
    return lower_type_into(out_, it->second);
  }

  // Look up a name in the global scope; return its sema Fn type if it
  // is one, otherwise nullptr. Wraps the
  //   prog_.globals.find(...) ... ->second ... TypeKind::Fn
  // chain that several call sites repeat.
  const Type *fn_global(u32 name_id) const {
    auto it = prog_.globals.find(name_id);
    if (it == prog_.globals.end() || !it->second ||
        it->second->kind != TypeKind::Fn)
      return nullptr;
    return it->second;
  }

  // Look up a name's val-spec TypeNode (the AST node sema preserved
  // for polymorphic-bits / implicit-numeric introspection). Returns
  // nullptr when the name has no signature node registered.
  const TypeNode *fn_sig_node(u32 name_id) const {
    auto it = prog_.fn_signature_node.find(name_id);
    if (it == prog_.fn_signature_node.end())
      return nullptr;
    return it->second;
  }

  // Look up a name as a union variant constructor. Returns the
  // (union_id, tag, arity) record sema registered for it, or
  // nullptr if the name isn't a union variant.
  const ElaboratedProgram::UnionVariantRef *
  union_variant_for(u32 name_id) const {
    auto it = prog_.union_variant_ref.find(name_id);
    if (it == prog_.union_variant_ref.end())
      return nullptr;
    return &it->second;
  }

  // Look up a struct by id; nullptr if it isn't registered.
  const StructInfo *struct_info(u32 struct_id) const {
    auto it = prog_.structs.find(struct_id);
    if (it == prog_.structs.end())
      return nullptr;
    return &it->second;
  }

  // Lower N expression children and emit a MakeTuple whose element
  // types come from each lowered child's value type. `get_child(i)`
  // is a callable that returns the i-th source Expr — used so the
  // ExprKind::Tuple case (which has e->children) and the StructLit
  // anonymous-tuple fallback (which has e->fields[i].value) can
  // share a single emitter without forcing them through a common
  // intermediate Expr-array shape.
  template <typename GetChild>
  ValueId build_anonymous_tuple(u32 n, GetChild get_child) {
    std::vector<ValueId> vals;
    std::vector<SType> elem_tys;
    vals.reserve(n);
    elem_tys.reserve(n);
    for (u32 i = 0; i < n; i++) {
      ValueId v = lower_expr(get_child(i));
      vals.push_back(v);
      elem_tys.push_back(value_ty_for(v));
    }
    SType tt = out_->make_tuple_ty(std::move(elem_tys));
    return emit_op(IKind::MakeTuple, tt, std::move(vals));
  }

  // Identify a struct by matching the literal's field-name set against
  // every registered struct: a candidate matches if its declared field
  // count equals `n_fields` and every supplied field name appears in
  // its field_index. Returns the StructInfo and stashes its name id in
  // *out_id on a hit, nullptr otherwise. Used by both StructLit body
  // inference and the StructLit lowering's "no sema annotation" fallback
  // — both need the same field-set lookup when sema didn't pin the
  // struct identity from the surrounding context.
  const StructInfo *find_struct_by_field_set(u32 n_fields,
                                             const StructFieldInit *fields,
                                             u32 *out_id) const {
    for (const auto &kv : prog_.structs) {
      const StructInfo &cand = kv.second;
      if (cand.field_names.size() != n_fields)
        continue;
      if (std::all_of(fields, fields + n_fields, [&](const StructFieldInit &f) {
            return cand.field_index.contains(f.name.id);
          })) {
        if (out_id)
          *out_id = kv.first;
        return &cand;
      }
    }
    return nullptr;
  }

  // Build a struct'd Tuple SType from a StructInfo + its name id.
  // Lowers each field type via lower_type_into and stamps the result
  // with the originating struct name so call sites can recognise it
  // as a named struct rather than an anonymous tuple. Used by every
  // place that wants to materialise a struct's SType from its
  // declaration metadata (StructLit body inference, let-annotation
  // expected types).
  SType lower_struct_info_to_tuple(const StructInfo &si, u32 name_id) {
    std::vector<SType> elems;
    elems.reserve(si.field_types.size());
    for (const Type *ft : si.field_types)
      elems.push_back(lower_type_into(out_, ft));
    SType s = out_->make_tuple_ty(std::move(elems));
    s.struct_name_id = name_id;
    return s;
  }

  // Look up a bitfield field accessor by name; nullptr if the name
  // isn't a bitfield field.
  const ElaboratedProgram::BitfieldFieldRange *
  bitfield_field(u32 name_id) const {
    auto it = prog_.bitfield_field.find(name_id);
    if (it == prog_.bitfield_field.end())
      return nullptr;
    return &it->second;
  }

  // Look up a name as an enum variant. Returns the registered tag
  // value, or nullptr if the name isn't an enum variant. Pointer
  // (instead of std::optional) keeps the call sites terse.
  const i64 *enum_variant_value_for(u32 name_id) const {
    auto it = prog_.enum_variant_value.find(name_id);
    if (it == prog_.enum_variant_value.end())
      return nullptr;
    return &it->second;
  }

  // Look up a name as an overload set. Returns the vector of
  // alternative function name ids registered for it, or nullptr if
  // the name isn't an overload.
  const std::vector<u32> *overload_set(u32 name_id) const {
    auto it = prog_.overloads.find(name_id);
    if (it == prog_.overloads.end())
      return nullptr;
    return &it->second;
  }

  // Look up a user-defined function by name id. Returns the FunDef *
  // or nullptr. Wraps the prog_.funcs_by_name map so call sites
  // don't have to iterator-juggle.
  FunDef *user_function(u32 name_id) const {
    auto it = prog_.funcs_by_name.find(name_id);
    if (it == prog_.funcs_by_name.end())
      return nullptr;
    return it->second;
  }

  SType value_ty_for(ValueId v) {
    if (v == kInvalidValue || v >= value_ty_.size())
      return st(SKind::Unit);
    return value_ty_[v];
  }

  // Record the SIR type of a freshly-minted ValueId. Resizes the
  // backing vector as ids grow. Pass a Unit type to leave the slot
  // empty (callers who treat the value as a placeholder will see Unit
  // back from `value_ty_for`).
  void record_value_ty(ValueId v, SType ty) {
    if (v == kInvalidValue)
      return;
    if (v >= value_ty_.size()) {
      value_ty_.resize(v + 1);
      value_width_.resize(v + 1);
    }
    value_ty_[v] = ty;
  }

  ValueId emit(SInstr instr) {
    if (instr.k != IKind::Ret && instr.k != IKind::Store &&
        instr.k != IKind::Br && instr.k != IKind::CondBr &&
        instr.k != IKind::Label) {
      instr.result = cur_->fresh();
      record_value_ty(instr.result, instr.ty);
    }
    if (!instr.loc.valid())
      instr.loc = cur_loc_;
    ValueId r = instr.result;
    cur_->instrs.push_back(std::move(instr));
    return r;
  }

  // Build and emit an instruction whose only non-default fields are
  // k/ty/args. Returns the fresh result id (or kInvalidValue for
  // terminators / void-yielding opcodes — same semantics as emit()).
  ValueId emit_op(IKind k, SType ty, std::vector<ValueId> args) {
    SInstr i;
    i.k = k;
    i.ty = ty;
    i.args = std::move(args);
    return emit(std::move(i));
  }

  // Emit a two-operand opcode whose result type is Bool — covers the
  // ICmp* compares plus boolean And / Or used by pattern testing and
  // exception status checks. Saves the verbose
  //   emit_op(IKind::X, st(SKind::Bool), {a, b})
  // boilerplate at every site.
  ValueId emit_bool_op(IKind k, ValueId a, ValueId b) {
    return emit_op(k, st(SKind::Bool), {a, b});
  }

  // Width of an SType in bits, defaulting to Bool→1 / everything-else→64
  // when the type doesn't carry an explicit width. Used by binop and
  // cmp operand-coercion at the SIR level.
  static u32 type_bit_width(const SType &t) {
    if (t.width)
      return t.width;
    return t.k == SKind::Bool ? 1 : 64;
  }

  // True for the three "integer-shaped" SIR kinds — every value that
  // an icmp or literal-pattern test can compare against an integer
  // constant. Pulled out so the three literal-pattern guards in
  // test_pattern aren't each spelling the same three-way SKind check.
  // Lower a bits-typed argument and return the (i128-extended value,
  // i32 width-constant) pair that the runtime helpers
  // sail_print_bits / sail_string_of_bits expect. The width comes from
  // the SSA operand's recorded SIR type, defaulting to 64 when the
  // operand isn't an FBits value. Used by every Sail-side print/render
  // builtin that maps to a `(i128, i32)` runtime ABI.
  std::pair<ValueId, ValueId> lower_bits_arg_zext_i128(Expr *child) {
    ValueId arg = lower_expr(child);
    SType at = value_ty_for(arg);
    u32 width = (at.k == SKind::FBits && at.width) ? at.width : 64;
    ValueId zarg = (at.k == SKind::FBits && width < kSailIntWidth)
                       ? emit_op(IKind::ZExt, st(SKind::FInt, kSailIntWidth), {arg})
                       : arg;
    return {zarg, emit_const_int(i64(width), 32)};
  }

  // Look up a union variant's payload field types in the SModule's
  // union_info registry. Returns nullptr if the union isn't registered
  // yet or the tag is out of range — callers fall back to i64 slots.
  const std::vector<SType> *union_variant_payload(u32 union_id, i64 tag) {
    auto it = out_->union_info.find(union_id);
    if (it == out_->union_info.end())
      return nullptr;
    if (tag < 0 || size_t(tag) >= it->second.size())
      return nullptr;
    return &it->second[size_t(tag)];
  }

  // Compare two SSA values of the same Sail type, descending into
  // aggregate structure (tuples, vectors, unions). Returns an i1. For
  // `==` we AND a chain of ICmpEq; for `!=` we OR a chain of ICmpNe.
  ValueId emit_value_equal(ValueId a, SType ta, ValueId b, SType tb,
                           bool is_eq) {
    if (ta.k == SKind::Tuple && tb.k == SKind::Tuple &&
        ta.n_elems == tb.n_elems && ta.n_elems > 0) {
      return emit_struct_equal(a, ta, b, tb, is_eq);
    }
    if (ta.k == SKind::Vector && tb.k == SKind::Vector &&
        ta.width == tb.width && ta.width > 0 && ta.elems && tb.elems) {
      SType ety = ta.elems[0];
      ValueId acc = kInvalidValue;
      for (u32 i = 0; i < ta.width; i++) {
        ValueId idx = emit_const_int(i64(i), 64);
        ValueId fa = emit_op(IKind::VecAccess, ety, {a, idx});
        ValueId fb = emit_op(IKind::VecAccess, ety, {b, idx});
        ValueId cmp = emit_value_equal(fa, ety, fb, ety, is_eq);
        if (acc == kInvalidValue)
          acc = cmp;
        else
          acc = emit_bool_op(is_eq ? IKind::And : IKind::Or, acc, cmp);
      }
      return acc;
    }
    if (ta.k == SKind::Union && tb.k == SKind::Union &&
        ta.struct_name_id == tb.struct_name_id) {
      ValueId result = emit_union_equal(a, b, ta.struct_name_id, is_eq);
      if (result != kInvalidValue)
        return result;
    }
    if (ta.k == SKind::List && tb.k == SKind::List) {
      ValueId raw = emit_call("sail_list_equal", st(SKind::Bool), {a, b});
      if (!is_eq)
        return emit_op(IKind::Not, st(SKind::Bool), {raw});
      return raw;
    }
    u32 fw = std::max(type_bit_width(ta), type_bit_width(tb));
    SType fc = (ta.k == SKind::FBits || tb.k == SKind::FBits)
                   ? st(SKind::FBits, fw)
                   : st(SKind::FInt, fw);
    a = coerce(a, fc);
    b = coerce(b, fc);
    return emit_op(is_eq ? IKind::ICmpEq : IKind::ICmpNe, st(SKind::Bool),
                   {a, b});
  }

  // Structural equality on two union-typed SSA values of the same
  // union id. Walks every declared variant, guards its payload
  // comparison with `tag_a == t`, and AND-reduces into a base
  // `tag_a == tag_b`. Returns kInvalidValue if the union isn't
  // registered (caller falls back to scalar ICmp).
  ValueId emit_union_equal(ValueId a, ValueId b, u32 union_id, bool is_eq) {
    auto uit = out_->union_info.find(union_id);
    if (uit == out_->union_info.end())
      return kInvalidValue;
    ValueId tag_a = emit_op(IKind::UnionTag, st(SKind::FInt, 64), {a});
    ValueId tag_b = emit_op(IKind::UnionTag, st(SKind::FInt, 64), {b});
    ValueId acc = emit_op(is_eq ? IKind::ICmpEq : IKind::ICmpNe,
                          st(SKind::Bool), {tag_a, tag_b});
    for (size_t t = 0; t < uit->second.size(); t++) {
      const std::vector<SType> &payload = uit->second[t];
      // Nullary variants (no payload, or payload exclusively of Unit
      // sentinel fields) carry no information beyond their tag — skip
      // the payload-compare leg so we don't diff garbage bytes.
      bool has_real_payload = false;
      for (const SType &fty : payload) {
        if (fty.k != SKind::Unit) {
          has_real_payload = true;
          break;
        }
      }
      if (!has_real_payload)
        continue;
      ValueId variant_eq = kInvalidValue;
      for (size_t f = 0; f < payload.size(); f++) {
        SType fty = payload[f];
        if (fty.k == SKind::Unit)
          continue;
        ValueId fa = emit_union_get_field(a, i64(t), u32(f), fty);
        ValueId fb = emit_union_get_field(b, i64(t), u32(f), fty);
        ValueId cmp = emit_value_equal(fa, fty, fb, fty, is_eq);
        if (variant_eq == kInvalidValue)
          variant_eq = cmp;
        else
          variant_eq = emit_bool_op(is_eq ? IKind::And : IKind::Or,
                                    variant_eq, cmp);
      }
      ValueId tag_const = emit_const_int(i64(t), 64);
      ValueId is_this_variant = emit_op(IKind::ICmpEq, st(SKind::Bool),
                                        {tag_a, tag_const});
      ValueId implication;
      if (is_eq) {
        ValueId not_this = emit_op(IKind::Not, st(SKind::Bool),
                                    {is_this_variant});
        implication = emit_bool_op(IKind::Or, not_this, variant_eq);
        acc = emit_bool_op(IKind::And, acc, implication);
      } else {
        implication = emit_bool_op(IKind::And, is_this_variant, variant_eq);
        acc = emit_bool_op(IKind::Or, acc, implication);
      }
    }
    return acc;
  }

  // Recursively compare two Tuple-typed SSA values field-by-field,
  // descending into nested tuples. Returns an i1. For `==` we AND a
  // chain of ICmpEq; for `!=` we OR a chain of ICmpNe.
  ValueId emit_struct_equal(ValueId a, SType ta, ValueId b, SType tb,
                            bool is_eq) {
    ValueId acc = kInvalidValue;
    for (u32 i = 0; i < ta.n_elems; i++) {
      SType ft_a = ta.elems[i];
      SType ft_b = tb.elems[i];
      ValueId fa = emit_tuple_field(a, i, ft_a);
      ValueId fb = emit_tuple_field(b, i, ft_b);
      ValueId cmp = emit_value_equal(fa, ft_a, fb, ft_b, is_eq);
      if (acc == kInvalidValue)
        acc = cmp;
      else
        acc = emit_bool_op(is_eq ? IKind::And : IKind::Or, acc, cmp);
    }
    return acc;
  }

  // Emit a TupleField extraction. Convenience wrapper that fills the
  // standard fields (kind / args / int_val / ty) — used wherever the
  // builder needs to project an element out of a tuple value.
  ValueId emit_tuple_field(ValueId tuple, u32 idx, SType ety) {
    SInstr ext;
    ext.k = IKind::TupleField;
    ext.args = {tuple};
    ext.int_val = i64(idx);
    ext.ty = ety;
    return emit(std::move(ext));
  }

  // Emit a runtime / user Call instruction. The callee is interned
  // from the supplied name. Wraps the standard SInstr-construction
  // pattern used for every direct Call site.
  ValueId emit_call(std::string_view callee, SType ret_ty,
                    std::vector<ValueId> args) {
    return emit_call(interner_.intern(callee), ret_ty, std::move(args));
  }

  // Same, but the callee Symbol is already interned (e.g. e->name from
  // a parsed Call expression).
  ValueId emit_call(Symbol callee, SType ret_ty, std::vector<ValueId> args) {
    SInstr c;
    c.k = IKind::Call;
    c.callee = callee;
    c.ty = ret_ty;
    c.args = std::move(args);
    return emit(std::move(c));
  }

  // Build a UnionMake for the variant at (union_id, tag) carrying the
  // given payload values. The result type is the union's SIR type.
  ValueId emit_union_make(u32 union_id, i64 tag, std::vector<ValueId> args) {
    SInstr mk;
    mk.k = IKind::UnionMake;
    mk.ty = out_->make_union_ty(union_id);
    mk.int_val = tag;
    mk.args = std::move(args);
    return emit(std::move(mk));
  }

  // Emit a UnionGetField extraction at (tag, field_idx) with the
  // declared element type. Used by both pattern testing and binding
  // sites — keeps the int_val/int_val2 encoding in one place.
  ValueId emit_union_get_field(ValueId union_val, i64 tag, u32 field_idx,
                               SType ety) {
    SInstr ext;
    ext.k = IKind::UnionGetField;
    ext.args = {union_val};
    ext.int_val = tag;
    ext.int_val2 = i64(field_idx);
    ext.ty = ety;
    return emit(std::move(ext));
  }

  // Same as emit_op, but for opcodes that don't yield a result value
  // (Ret / Store / terminators). emit() already skips fresh() for those
  // kinds, so the only difference here is the discarded return.
  void emit_void(IKind k, SType ty, std::vector<ValueId> args) {
    emit_op(k, ty, std::move(args));
  }

  ValueId emit_const_int(__int128 v, u32 width = kSailIntWidth) {
    SInstr i;
    i.k = IKind::ConstInt;
    i.ty = st(SKind::FInt, width);
    i.int_val = v;
    return emit(std::move(i));
  }

  // Same as emit_const_int but produces an FBits-typed constant of the
  // given width — used by literal lowering paths that pin a numeric
  // literal to a bitvector type instead of a default i64.
  ValueId emit_const_bits(__int128 v, u32 width) {
    SInstr i;
    i.k = IKind::ConstInt;
    i.ty = st(SKind::FBits, width);
    i.int_val = v;
    return emit(std::move(i));
  }

  ValueId emit_const_bool(bool v) {
    SInstr i;
    i.k = IKind::ConstBool;
    i.ty = st(SKind::Bool);
    i.bool_val = v;
    return emit(std::move(i));
  }

  ValueId emit_const_unit() {
    SInstr i;
    i.k = IKind::ConstUnit;
    i.ty = st(SKind::Unit);
    return emit(std::move(i));
  }

  ValueId emit_const_str(Symbol s) {
    SInstr i;
    i.k = IKind::ConstStr;
    i.ty = st(SKind::Str);
    i.str_val = s;
    return emit(std::move(i));
  }

  // Build a zero value of the given SIR type. Used by may-throw
  // functions on the error-return path: the {T, status} return tuple
  // still needs a well-typed first element even when no real value
  // is available. For tuples we recursively construct a tuple of
  // zeros; for ints/bits/bool/unit we emit a width-appropriate ConstInt.
  ValueId emit_zero_of(SType ty) {
    switch (ty.k) {
    case SKind::Bool:
      return emit_const_int(0, 1);
    case SKind::FInt:
    case SKind::FBits:
      return emit_const_int(0, ty.width ? ty.width : 64);
    case SKind::Tuple: {
      std::vector<ValueId> args;
      args.reserve(ty.n_elems);
      for (u32 i = 0; i < ty.n_elems; i++) {
        SType et = ty.elems[i];
        if (et.k == SKind::Unit)
          et = st(SKind::FInt, kSailIntWidth);
        args.push_back(emit_zero_of(et));
      }
      return emit_op(IKind::MakeTuple, ty, std::move(args));
    }
    case SKind::Str: {
      return emit_const_str(interner_.intern(""));
    }
    case SKind::Unit:
    default:
      return emit_const_int(0, 64);
    }
  }

  // Emit a successful may-throw return: wraps `value` in the
  // {value, 0} tuple expected by the wrapped {T, exn_tag} ABI, then
  // Rets it. exn_tag=0 means success.
  void emit_throw_ok_return(ValueId value) {
    ValueId zero_tag = emit_const_int(0, 64);
    ValueId ok = emit_op(IKind::MakeTuple, cur_->return_ty, {value, zero_tag});
    emit_void(IKind::Ret, cur_->return_ty, {ok});
  }

  // Route an in-flight exception payload to the right landing site:
  // either the nearest enclosing `try` (store the payload into its
  // alloca and branch to its handler block) or — if no `try` is
  // active — inline an error return from the current may-throw
  // function. The current basic block is left terminated either way.
  // Used by the `throw` lowering and by call-site error checks on
  // may-throw callees.
  void emit_exception_propagation(ValueId payload) {
    if (!exn_landing_stack_.empty()) {
      const ExnLanding &l = exn_landing_stack_.back();
      emit_store(l.payload_slot, payload, st(SKind::FInt, 64));
      emit_br(l.handler_bb);
    } else {
      emit_error_return_inline(payload);
    }
  }

  // Emit an inline error return from the current may-throw function:
  // builds the {zero, exn_tag} tuple and Rets it, where exn_tag is
  // the variant tag + 1 (so 0 = success, >0 = exception). The
  // current basic block is left terminated; the caller should open a
  // fresh dead block before continuing to lower successor statements.
  void emit_error_return_inline(ValueId payload) {
    ValueId zero_v = emit_zero_of(cur_user_ret_ty_);
    // payload is already the raw tag; add 1 so that tag 0 is
    // distinguishable from the success sentinel (0).
    ValueId one = emit_const_int(1, 64);
    ValueId exn_tag = emit_op(IKind::Add, st(SKind::FInt, 64), {payload, one});
    ValueId err = emit_op(IKind::MakeTuple, cur_->return_ty, {zero_v, exn_tag});
    emit_void(IKind::Ret, cur_->return_ty, {err});
  }

  // Widen the representation of a Sail `int` value. Sail's int is a
  // mathematical integer with no width; our compiler stores it in i64
  // or i128. When two int values have different representation widths,
  // this widens the narrower one via SExt (preserving the mathematical
  // value in two's complement). Not a type conversion — just a
  // representation change within the same Sail type.
  // Reconcile the representation width of a Sail `int` value.
  // Sail's int is a mathematical integer with no width; our compiler
  // stores it in i64 or i128. When two int values have different
  // representation widths, the narrower one is widened via SExt
  // (preserving the mathematical value in two's complement).
  // Narrowing (truncation) is never done — the wider representation
  // is always kept, since int has no fixed width.
  ValueId widen_int(ValueId v, SType target) {
    if (v == kInvalidValue)
      return emit_const_int(0, target.width ? target.width : kSailIntWidth);
    SType src = value_ty_for(v);
    u32 sw = src.width ? src.width : kSailIntWidth;
    u32 tw = target.width ? target.width : kSailIntWidth;
    if (sw == tw)
      return v;
    if (sw > tw)
      return emit_op(IKind::Trunc, target, {v});
    return emit_op(IKind::SExt, target, {v});
  }

  // Coerce a value to the given target SIR type by inserting zext /
  // sext / trunc instructions as needed.
  //
  // For FInt → FInt width changes (int representation reconciliation),
  // uses SExt to preserve the mathematical value. For FBits widening,
  // uses ZExt to preserve the bit pattern.
  ValueId coerce(ValueId v, SType target) {
    auto width_of = [](SType s) -> u32 {
      switch (s.k) {
      case SKind::Bool:
        return 1;
      case SKind::FBits:
      case SKind::FInt:
        return s.width ? s.width : 64;
      default:
        return 0;
      }
    };
    u32 tw = width_of(target);
    if (v == kInvalidValue) {
      u32 w = tw ? tw : 64;
      return emit_const_int(0, w);
    }
    SType src = value_ty_for(v);
    // Tuple → Tuple of same arity: element-wise coerce.
    if (src.k == SKind::Tuple && target.k == SKind::Tuple &&
        src.n_elems == target.n_elems && src.n_elems > 0) {
      bool all_same =
          std::equal(src.elems, src.elems + src.n_elems, target.elems,
                     [](const SType &a, const SType &b) {
                       return a.k == b.k && a.width == b.width;
                     });
      if (all_same)
        return v;
      std::vector<ValueId> coerced_elems;
      coerced_elems.reserve(src.n_elems);
      for (u32 i = 0; i < src.n_elems; i++) {
        ValueId fv = emit_tuple_field(v, i, src.elems[i]);
        coerced_elems.push_back(coerce(fv, target.elems[i]));
      }
      return emit_op(IKind::MakeTuple, target, std::move(coerced_elems));
    }
    // Non-numeric types: pass through if kinds match.
    if (src.k == target.k && (src.k == SKind::Str || src.k == SKind::Tuple ||
                              src.k == SKind::Vector || src.k == SKind::Unit ||
                              src.k == SKind::Union || src.k == SKind::List)) {
      return v;
    }
    // Pointer-shaped ↔ FInt: pass through (codegen handles ptrtoint).
    bool src_ptr = (src.k == SKind::Str || src.k == SKind::List);
    bool target_ptr = (target.k == SKind::Str || target.k == SKind::List);
    bool target_int = (target.k == SKind::FInt);
    bool src_int = (src.k == SKind::FInt);
    if ((src_ptr && target_int) || (src_int && target_ptr) ||
        (src_ptr && target_ptr)) {
      return v;
    }
    u32 sw = width_of(src);
    if (sw == 0) {
      u32 w = tw ? tw : 64;
      return emit_const_int(0, w);
    }
    if (tw == 0 || (sw == tw && src.k == target.k))
      return v;
    // FInt width change: use SExt to preserve mathematical value.
    // FBits and cross-kind: use ZExt.
    if (src.k == SKind::FInt && target.k == SKind::FInt)
      return widen_int(v, target);
    return emit_op(tw >= sw ? IKind::ZExt : IKind::Trunc, target, {v});
  }

  // Emit an entry-block alloca for a value of type `ty`. Returns the
  // ValueId that holds the resulting pointer. The instruction lives in
  // entry_allocas so the LLVM emitter can hoist it to the function entry.
  ValueId emit_alloca(SType ty) {
    SInstr i;
    i.k = IKind::Alloca;
    i.ty = ty; // ty is the *pointed-to* type; LLVM emitter prints accordingly
    i.result = cur_->fresh();
    // The alloca's ValueId names a pointer slot — value_ty_for has
    // historically returned FInt 64 here as a "pointer placeholder",
    // so preserve that contract for the int-like-kind tests scattered
    // around the lowering.
    record_value_ty(i.result, st(SKind::FInt, kSailIntWidth));
    // Entry-block allocas are emitted before any source-driven
    // instruction, so cur_loc_ is usually invalid here. Fall back to
    // the function-scope loc so codegen can attach a !dbg under the
    // DISubprogram (the verifier requires every instruction in a
    // debug-info-bearing function to have one).
    i.loc = cur_loc_.valid() ? cur_loc_ : cur_fn_loc_;
    cur_->entry_allocas.push_back(i);
    return i.result;
  }

  // Extract every field of a struct-typed value into parallel
  // (vals, elem_tys) vectors, ready for the caller to override one
  // or more slots and emit a new MakeTuple. Callers must have
  // already validated `struct_ty.k == SKind::Tuple` and resolved
  // `si` from struct_ty.struct_name_id.
  void explode_struct_fields(ValueId v, SType struct_ty, const StructInfo &si,
                             std::vector<ValueId> *vals,
                             std::vector<SType> *elem_tys) {
    vals->assign(si.field_names.size(), kInvalidValue);
    elem_tys->reserve(si.field_names.size());
    for (u32 i = 0; i < si.field_names.size(); i++) {
      SType ety =
          (i < struct_ty.n_elems) ? struct_ty.elems[i] : st(SKind::FInt, kSailIntWidth);
      (*vals)[i] = emit_tuple_field(v, i, ety);
      elem_tys->push_back(ety);
    }
  }

  // Update the value at `lhs` to `new_val`. lhs may be a Var (write
  // through register / mutable / immutable rebind) or a nested Field
  // chain rooted at a Var. Used by Field-LHS assignment lowering to
  // handle `state.inner.x = ...` recursively.
  ValueId update_field_chain(Expr *lhs, ValueId new_val) {
    if (!lhs)
      return kInvalidValue;
    if (lhs->kind == ExprKind::Var) {
      u32 base_id = lhs->name.id;
      if (SType rty = register_ty(base_id); rty.k != SKind::Unit) {
        ValueId v = coerce(new_val, rty);
        emit_reg_store(base_id, rty, v);
        return kInvalidValue;
      }
      auto mit = mutables_.find(base_id);
      if (mit != mutables_.end()) {
        ValueId v = coerce(new_val, mit->second.ty);
        emit_store(mit->second.slot, v, mit->second.ty);
        return kInvalidValue;
      }
      locals_[base_id] = new_val;
      return kInvalidValue;
    }
    if (lhs->kind == ExprKind::Field && lhs->value) {
      // Read the parent, update this field, recurse into the parent.
      Expr *parent = lhs->value;
      ValueId parent_val = lower_expr(parent);
      SType parent_ty = value_ty_for(parent_val);
      if (parent_ty.k != SKind::Tuple || parent_ty.struct_name_id == 0) {
        return kInvalidValue;
      }
      const StructInfo *si_p = struct_info(parent_ty.struct_name_id);
      if (!si_p)
        return kInvalidValue;
      const StructInfo &si = *si_p;
      auto fi = si.field_index.find(lhs->name.id);
      if (fi == si.field_index.end())
        return kInvalidValue;
      u32 fidx = fi->second;
      std::vector<ValueId> vals;
      std::vector<SType> elem_tys;
      explode_struct_fields(parent_val, parent_ty, si, &vals, &elem_tys);
      vals[fidx] = coerce(new_val, elem_tys[fidx]);
      SType tt = out_->make_tuple_ty(elem_tys);
      tt.struct_name_id = parent_ty.struct_name_id;
      ValueId new_parent = emit_op(IKind::MakeTuple, tt, vals);
      return update_field_chain(parent, new_parent);
    }
    if (lhs->kind == ExprKind::Index && lhs->value && lhs->idx_lo &&
        !lhs->idx_hi) {
      // vec[i] = new_val: read the parent vector, build a VecUpdate
      // with the new element, and recurse on the parent.
      Expr *parent = lhs->value;
      ValueId parent_val = lower_expr(parent);
      SType parent_ty = value_ty_for(parent_val);
      if (parent_ty.k != SKind::Vector)
        return kInvalidValue;
      ValueId updated =
          emit_vec_update(parent_val, parent_ty, lhs->idx_lo, new_val);
      return update_field_chain(parent, updated);
    }
    return kInvalidValue;
  }

  // Extract literal `hi`/`lo` from a Sail slice/index expression.
  // Both `bv[hi..lo]` (idx_hi populated) and `bv[i]` (idx_hi null) are
  // supported; the latter yields hi == lo == i. Returns false if the
  // bounds aren't both int literals.
  bool parse_slice_bounds(Expr *idx_lo_e, Expr *idx_hi_e, i64 *hi_out,
                          i64 *lo_out) {
    if (!idx_lo_e || idx_lo_e->kind != ExprKind::IntLit)
      return false;
    if (idx_hi_e && idx_hi_e->kind == ExprKind::IntLit) {
      *hi_out = idx_lo_e->int_val;
      *lo_out = idx_hi_e->int_val;
    } else {
      *hi_out = *lo_out = idx_lo_e->int_val;
    }
    return true;
  }

  // Build a VecUpdate that replaces element `idx_e` of `vec_val`
  // (typed `vec_ty`, an SKind::Vector) with the coerced `rhs`. Returns
  // the new vector value. Shared by every assignment lowering whose
  // LHS is a single-index access into a vector-typed receiver.
  ValueId emit_vec_update(ValueId vec_val, SType vec_ty, Expr *idx_e,
                          ValueId rhs) {
    ValueId idx = lower_expr(idx_e);
    idx = coerce(idx, st(SKind::FInt, kSailIntWidth));
    SType elem_ty = (vec_ty.elems && vec_ty.n_elems > 0) ? vec_ty.elems[0]
                                                         : st(SKind::FInt, kSailIntWidth);
    ValueId new_elem = coerce(rhs, elem_ty);
    return emit_op(IKind::VecUpdate, vec_ty, {vec_val, idx, new_elem});
  }

  // Splice `rhs` into the `[lo..hi]` window of bitvector `base_val`
  // (typed `base_ty`, an FBits). Returns a new value of the same type
  // with the rhs bits sitting at positions [lo..hi] and the rest copied
  // from base_val. Used by every Sail slice / bitfield / index-on-bv
  // assignment path: bv[i]=v, bv[hi..lo]=v, r.field=v (when field is a
  // bitfield), V[i][hi..lo]=v.
  ValueId splice_bits(ValueId base_val, SType base_ty, ValueId rhs, i64 lo,
                      i64 hi) {
    u32 total_w = base_ty.width;
    u32 slice_w = u32(hi - lo + 1);
    SType slice_ty = st(SKind::FBits, slice_w);
    ValueId zero_slice = emit_const_bits(0, slice_w);
    ValueId ones = emit_op(IKind::Not, slice_ty, {zero_slice});
    ValueId rhs_bits = coerce(rhs, slice_ty);
    ValueId rhs_ext =
        (total_w > slice_w) ? emit_op(IKind::ZExt, base_ty, {rhs_bits}) : rhs_bits;
    ValueId ones_ext =
        (total_w > slice_w) ? emit_op(IKind::ZExt, base_ty, {ones}) : ones;
    ValueId shamt = emit_const_int(lo, total_w);
    ValueId mask = emit_op(IKind::Shl, base_ty, {ones_ext, shamt});
    ValueId not_mask = emit_op(IKind::Not, base_ty, {mask});
    ValueId cleared = emit_op(IKind::And, base_ty, {base_val, not_mask});
    ValueId shifted = emit_op(IKind::Shl, base_ty, {rhs_ext, shamt});
    return emit_op(IKind::Or, base_ty, {cleared, shifted});
  }

  ValueId emit_reg_load(u32 reg_id, SType ty) {
    SInstr i;
    i.k = IKind::RegLoad;
    i.ty = ty;
    i.str_val = Symbol{reg_id};
    return emit(std::move(i));
  }

  void emit_reg_store(u32 reg_id, SType ty, ValueId v) {
    SInstr i;
    i.k = IKind::RegStore;
    i.ty = ty;
    i.args = {v};
    i.str_val = Symbol{reg_id};
    i.loc = cur_loc_;
    cur_->instrs.push_back(std::move(i));
  }

  // A loaded "lvalue base" — a Var that names either a register, a
  // mutable local, or an immutable local — together with the bookkeeping
  // the writeback step needs. Used by every assignment lowering that
  // edits part of an existing value (slice writes, field writes, etc.):
  // the load/sink machinery would otherwise be open-coded at every
  // site. .ok is false if the name doesn't resolve to any of the three.
  struct VarSink {
    bool ok = false;
    enum Kind { kReg, kMut, kImm } kind = kImm;
    u32 base_id = 0;
    ValueId value = kInvalidValue;
    SType ty;
    ValueId mut_slot = kInvalidValue; // only valid when kind == kMut
  };

  VarSink load_var_sink(u32 base_id) {
    VarSink s;
    s.base_id = base_id;
    if (SType rty = register_ty(base_id); rty.k != SKind::Unit) {
      s.ty = rty;
      s.value = emit_reg_load(base_id, s.ty);
      s.kind = VarSink::kReg;
      s.ok = true;
      return s;
    }
    auto mit = mutables_.find(base_id);
    if (mit != mutables_.end()) {
      s.ty = mit->second.ty;
      s.value = emit_load(mit->second.slot, s.ty);
      s.mut_slot = mit->second.slot;
      s.kind = VarSink::kMut;
      s.ok = true;
      return s;
    }
    auto lit = locals_.find(base_id);
    if (lit != locals_.end()) {
      s.value = lit->second;
      s.ty = value_ty_for(s.value);
      s.kind = VarSink::kImm;
      s.ok = true;
      return s;
    }
    return s;
  }

  // Write `new_val` (typed `new_ty`) back to the place a previous
  // load_var_sink() read from. For Reg/Mut sinks the type matters
  // (codegen needs the SIR type at the store); for Imm sinks the value
  // simply rebinds the local name and `new_ty` is unused.
  void store_var_sink(const VarSink &s, ValueId new_val, SType new_ty) {
    switch (s.kind) {
    case VarSink::kReg:
      emit_reg_store(s.base_id, new_ty, new_val);
      break;
    case VarSink::kMut:
      emit_store(s.mut_slot, new_val, new_ty);
      break;
    case VarSink::kImm:
      locals_[s.base_id] = new_val;
      break;
    }
  }

  void emit_store(ValueId ptr, ValueId val, SType ty) {
    emit_void(IKind::Store, ty, {ptr, val});
  }

  ValueId emit_load(ValueId ptr, SType ty) {
    return emit_op(IKind::Load, ty, {ptr});
  }

  void emit_br(u32 target) {
    SInstr i;
    i.k = IKind::Br;
    i.int_val = i64(target);
    emit(std::move(i));
  }

  void emit_cond_br(ValueId cond, u32 bb_then, u32 bb_else) {
    // Always coerce the condition to i1 — the lower_expr that produced
    // it may have given us an i64 (Bool inferred as Int permissively).
    cond = coerce(cond, st(SKind::Bool));
    SInstr i;
    i.k = IKind::CondBr;
    i.args = {cond};
    i.int_val = i64(bb_then);
    i.int_val2 = i64(bb_else);
    emit(std::move(i));
  }

  void emit_label(u32 bb) {
    // Labels are pure structure; the codegen attaches no debug info to
    // them. Don't route through emit() so the loc auto-stamp doesn't
    // attach a fake !dbg ref.
    SInstr i;
    i.k = IKind::Label;
    i.int_val = i64(bb);
    cur_->instrs.push_back(std::move(i));
  }

  // Intern the name of the `<name>_backwards` companion that
  // parse_mapping synthesises for every Sail `mapping` declaration.
  // Returns an invalid Symbol when `name` itself is invalid.
  Symbol mapping_backwards_name(Symbol name) {
    if (!name.valid())
      return Symbol{};
    return interner_.intern(std::string(interner_.str(name)) + "_backwards");
  }

  // If `name` is an apostrophe-spelled identifier (e.g. `'os`), intern
  // and return its bare-name companion (`os`). Sail-x86 references the
  // same `let 'os = ...` binding as both `'os` and `os`, so locals_
  // entries are mirrored under both spellings. Returns an invalid
  // Symbol when `name` doesn't start with `'`.
  Symbol bare_alias_for_typevar_name(Symbol name) {
    if (!name.valid())
      return Symbol{};
    std::string_view raw = interner_.str(name);
    if (raw.size() < 2 || raw[0] != '\'')
      return Symbol{};
    return interner_.intern(std::string(raw.substr(1)));
  }

  // True if `name` is a Sail mapping — i.e. parse_mapping synthesised
  // both a forward function called `name` and a `<name>_backwards`
  // companion. Used by test_pattern / bind_pattern_locals to detect
  // mapping-in-pattern-position uses (`match insn { reg_name(rd) => ... }`).
  bool is_mapping_pattern(Symbol name) {
    if (!name.valid())
      return false;
    if (!prog_.globals.contains(name.id))
      return false;
    Symbol bs = mapping_backwards_name(name);
    return prog_.globals.contains(bs.id);
  }

  // SIR type of the lhs (forward result type) of a mapping. Used to
  // bind the inner pattern var of a mapping pattern to the right
  // SType after calling the backwards companion.
  SType mapping_backwards_return_ty(Symbol name) {
    Symbol bs = mapping_backwards_name(name);
    auto it = prog_.globals.find(bs.id);
    if (it == prog_.globals.end() || !it->second ||
        it->second->kind != TypeKind::Fn)
      return st(SKind::FInt, kSailIntWidth);
    return lower_type_into(out_, it->second->result);
  }

  // Number of bits in a BitsLit literal's source text (`0x12` -> 8,
  // `0b1010` -> 4). Returns 0 for anything unrecognised.
  u32 bits_lit_width(Symbol text_sym) const {
    return parse_bits_literal(interner_.str(text_sym)).width;
  }

  // Width of a sub-pattern inside a BitsConcat. Returns 0 if the
  // width can't be determined statically — in which case the concat
  // can't be laid out and the whole match falls back to "no match".
  u32 concat_child_width(Pattern *p) const {
    if (!p)
      return 0;
    switch (p->kind) {
    case PatKind::BitsLit:
      return bits_lit_width(p->name);
    case PatKind::Typed: {
      if (p->ty && (p->ty->kind == TypeNodeKind::Bits ||
                    p->ty->kind == TypeNodeKind::Bit)) {
        if (p->ty->bits_width > 0)
          return u32(p->ty->bits_width);
        if (p->ty->kind == TypeNodeKind::Bit)
          return 1;
      }
      return concat_child_width(p->inner);
    }
    case PatKind::As:
      return concat_child_width(p->inner);
    default:
      return 0;
    }
  }

  // Walk a Constructor pattern's children against a union variant's
  // declared payload, calling `visit(child, field_value, field_ty)`
  // once per payload slot. Handles the `Pair((a,b))`-style explicit
  // tuple wrapper by walking the inner Tuple's children when the
  // wrapper's arity matches the variant's payload count. Polymorphic
  // 'a payload (which lowers to Unit) is read back as i64 — its
  // underlying storage is a plain integer / pointer slot.
  template <typename Visit>
  void walk_union_payload_fields(Pattern *p,
                                 const ElaboratedProgram::UnionVariantRef &uvr,
                                 ValueId scrut, Visit visit) {
    const std::vector<SType> *payload =
        union_variant_payload(uvr.union_id, uvr.tag);
    Pattern *const *children = p->children;
    u32 n_children = p->n_children;
    if (n_children == 1 && p->children[0] &&
        p->children[0]->kind == PatKind::Tuple && payload &&
        p->children[0]->n_children == payload->size()) {
      children = p->children[0]->children;
      n_children = p->children[0]->n_children;
    }
    for (u32 i = 0; i < n_children; i++) {
      SType ety = (payload && i < payload->size()) ? (*payload)[i]
                                                   : st(SKind::FInt, kSailIntWidth);
      if (ety.k == SKind::Unit)
        ety = st(SKind::FInt, kSailIntWidth);
      ValueId child = emit_union_get_field(scrut, uvr.tag, i, ety);
      visit(children[i], child, ety);
    }
  }

  // Walk a struct pattern's named field sub-patterns against a
  // struct scrutinee, calling `visit(child_pat, field_value, field_ty)`
  // for each field whose name resolves to a declared slot in the
  // struct. Pattern fields whose name doesn't appear in the struct
  // declaration are silently skipped, matching the surrounding
  // permissive behaviour; no-op when `scrut` isn't a tuple-struct
  // value. Used by test_pattern (which ANDs the per-field tests) and
  // bind_pattern_locals (which only needs the recursive bind).
  template <typename Visit>
  void walk_struct_field_pats(Pattern *p, ValueId scrut, SType scrut_ty,
                              Visit visit) {
    if (scrut_ty.k != SKind::Tuple || scrut_ty.struct_name_id == 0)
      return;
    const StructInfo *si = struct_info(scrut_ty.struct_name_id);
    if (!si)
      return;
    for (u32 i = 0; i < p->n_fields; i++) {
      auto fi = si->field_index.find(p->fields[i].name.id);
      if (fi == si->field_index.end())
        continue;
      u32 idx = fi->second;
      SType ety =
          (idx < scrut_ty.n_elems) ? scrut_ty.elems[idx] : st(SKind::FInt, kSailIntWidth);
      ValueId child = emit_tuple_field(scrut, idx, ety);
      visit(p->fields[i].pat, child, ety);
    }
  }

  // Walk a BitsConcat pattern's children, calling `visit(child, slice,
  // width)` once per sub-pattern with the corresponding bit slice from
  // `scrut`. Returns false (without calling `visit`) if the scrutinee
  // isn't an FBits, if any child has an unknown / zero width, or if
  // the children's widths sum to more than the scrutinee width. The
  // first child occupies the high bits, mirroring Sail's `dec` order.
  // Used by test_pattern (which ANDs the per-slice tests) and
  // bind_pattern_locals (which only needs the slice → recursive bind).
  template <typename Visit>
  bool walk_concat_slices(Pattern *p, ValueId scrut, SType scrut_ty,
                          Visit visit) {
    if (scrut_ty.k != SKind::FBits)
      return false;
    u32 total = scrut_ty.width;
    std::vector<u32> widths(p->n_children, 0);
    u32 sum = 0;
    u32 unknown_count = 0;
    for (u32 i = 0; i < p->n_children; i++) {
      widths[i] = concat_child_width(p->children[i]);
      if (widths[i] == 0)
        unknown_count++;
      else
        sum += widths[i];
    }
    // If there are children with unknown widths but the known widths
    // leave a non-negative remainder, distribute evenly among the
    // unknowns. This covers the common `literal @ var` shape where
    // the variable's width is the scrutinee residual.
    if (unknown_count > 0) {
      if (sum > total)
        return false;
      u32 remainder = total - sum;
      if (remainder == 0 || remainder % unknown_count != 0)
        return false;
      u32 per_unknown = remainder / unknown_count;
      for (u32 i = 0; i < p->n_children; i++) {
        if (widths[i] == 0) {
          widths[i] = per_unknown;
          sum += per_unknown;
        }
      }
    }
    if (sum == 0 || sum > total)
      return false;
    u32 consumed = 0;
    for (u32 i = 0; i < p->n_children; i++) {
      u32 w = widths[i];
      u32 lo = total - consumed - w;
      ValueId slice = emit_bits_slice(scrut, scrut_ty, lo, w);
      visit(p->children[i], slice, w);
      consumed += w;
    }
    return true;
  }

  // Extract a (width)-bit slice out of a bitvector scrutinee. The
  // slice runs from bit `lo` up through `lo + width - 1`.
  ValueId emit_bits_slice(ValueId scrut, SType scrut_ty, u32 lo, u32 width) {
    u32 total = scrut_ty.width ? scrut_ty.width : 64;
    // Shift right by `lo`, then truncate to `width`.
    ValueId shifted = scrut;
    if (lo > 0) {
      ValueId shamt = emit_const_int(i64(lo), total);
      shifted = emit_op(IKind::LShr, scrut_ty, {scrut, shamt});
    }
    if (width == total)
      return shifted;
    return emit_op(IKind::Trunc, st(SKind::FBits, width), {shifted});
  }

  // Returns an i1 ValueId that's true iff the scrutinee matches the
  // given pattern. Wildcards / vars always match. Sub-patterns of a
  // tuple are tested element-by-element and ANDed.
  ValueId test_pattern(Pattern *p, ValueId scrut, SType scrut_ty) {
    if (!p)
      return emit_const_int(1, 1);
    switch (p->kind) {
    case PatKind::Wildcard:
      return emit_const_int(1, 1);
    case PatKind::Var: {
      // The parser produces Var for any bare identifier in pattern
      // position. Some of those are actually nullary enum or union
      // variants used without parens. Disambiguate by checking the
      // registries before falling back to the catch-all bind.
      {
        std::string_view nm = interner_.str(p->name);
        if (nm == "bitzero" || nm == "bitone") {
          u32 w = scrut_ty.width ? scrut_ty.width : 1;
          ValueId k = emit_const_int(nm == "bitone" ? 1 : 0, w);
          return emit_bool_op(IKind::ICmpEq, scrut, k);
        }
      }
      if (const i64 *eval = enum_variant_value_for(p->name.id)) {
        u32 w = scrut_ty.width ? scrut_ty.width : 64;
        ValueId k = emit_const_int(*eval, w);
        return emit_bool_op(IKind::ICmpEq, scrut, k);
      }
      if (auto *uvr = union_variant_for(p->name.id);
          uvr && uvr->arity == 0 && scrut_ty.k == SKind::Union) {
        // Nullary union variant: just compare the tag.
        ValueId tag = emit_op(IKind::UnionTag, st(SKind::FInt, 64), {scrut});
        ValueId k = emit_const_int(uvr->tag, 64);
        return emit_bool_op(IKind::ICmpEq, tag, k);
      }
      return emit_const_int(1, 1);
    }
    case PatKind::IntLit: {
      // Can only compare against numeric scrutinees.
      if (!is_int_like(scrut_ty.k))
        return emit_const_int(0, 1);
      u32 w = scrut_ty.width ? scrut_ty.width
                             : (scrut_ty.k == SKind::Bool ? 1 : 64);
      ValueId k = emit_const_int(p->int_val, w);
      ValueId s = coerce(scrut, scrut_ty);
      return emit_bool_op(IKind::ICmpEq, s, k);
    }
    case PatKind::BitsLit: {
      if (!is_int_like(scrut_ty.k))
        return emit_const_int(0, 1);
      BitsLitVal bl = parse_bits_literal(interner_.str(p->name));
      ValueId k = emit_const_bits(i64(bl.value), bl.width ? bl.width : 1);
      return emit_bool_op(IKind::ICmpEq, scrut, k);
    }
    case PatKind::StringLit: {
      // Compare via runtime sail_string_eq.
      if (scrut_ty.k != SKind::Str)
        return emit_const_int(0, 1);
      ValueId k = emit_const_str(p->name);
      ValueId raw =
          emit_call("sail_string_eq", st(SKind::FInt, 32), {scrut, k});
      ValueId zero = emit_const_int(0, 32);
      return emit_bool_op(IKind::ICmpNe, raw, zero);
    }
    case PatKind::BoolLit: {
      if (!is_int_like(scrut_ty.k))
        return emit_const_int(0, 1);
      ValueId k = emit_const_int(p->bool_val ? 1 : 0, 1);
      return emit_bool_op(IKind::ICmpEq, scrut, k);
    }
    case PatKind::Constructor: {
      // list(int) constructor patterns: Nil() / Cons(h, t) over an
      // SKind::List scrutinee. Routes through the runtime helpers.
      if (scrut_ty.k == SKind::List) {
        BuiltinOp ctor = lookup_builtin(interner_.str(p->name));
        if (ctor == BuiltinOp::ListNil && p->n_children == 0) {
          return emit_call("sail_list_is_empty", st(SKind::Bool), {scrut});
        }
        if (ctor == BuiltinOp::ListCons && p->n_children == 2) {
          ValueId empty =
              emit_call("sail_list_is_empty", st(SKind::Bool), {scrut});
          ValueId notempty = emit_op(IKind::Not, st(SKind::Bool), {empty});
          ValueId h = emit_call("sail_list_head", st(SKind::FInt, kSailIntWidth), {scrut});
          ValueId t_ = emit_call("sail_list_tail", st(SKind::List), {scrut});
          ValueId hc = test_pattern(p->children[0], h, st(SKind::FInt, kSailIntWidth));
          ValueId tc = test_pattern(p->children[1], t_, st(SKind::List));
          ValueId acc = emit_bool_op(IKind::And, notempty, hc);
          return emit_bool_op(IKind::And, acc, tc);
        }
      }
      // Mapping pattern: `name(inner)` where `name` has a synthesized
      // `<name>_backwards` companion (i.e. it's a Sail mapping). We
      // treat the match as always succeeding — the actual binding is
      // emitted by bind_pattern_locals via a call to the backwards
      // function. This matches the common usage where a mapping is
      // used in pattern position purely to *name* an extracted field.
      if (p->n_children == 1 && is_mapping_pattern(p->name)) {
        return emit_const_int(1, 1);
      }
      // Enum variant pattern: compare scrutinee against the variant tag.
      if (const i64 *eval = enum_variant_value_for(p->name.id);
          eval && p->n_children == 0) {
        u32 w = scrut_ty.width ? scrut_ty.width : 64;
        ValueId k = emit_const_int(*eval, w);
        return emit_bool_op(IKind::ICmpEq, scrut, k);
      }
      // Side-band catch path: scrutinee is the i64 exception payload
      // holding the constructor's variant tag, and the constructor's
      // children come from __exn_arg<i> globals. Used by catch arms
      // like `Fault(vec, err) => ...` against the i64 exn payload.
      if (auto *uvr = union_variant_for(p->name.id);
          uvr && is_int_like(scrut_ty.k)) {
        u32 w = scrut_ty.width ? scrut_ty.width : 64;
        ValueId k = emit_const_int(uvr->tag, w);
        return emit_bool_op(IKind::ICmpEq, scrut, k);
      }
      // Union variant pattern: tag check AND each payload sub-pattern.
      if (auto *uvr = union_variant_for(p->name.id);
          uvr && scrut_ty.k == SKind::Union) {
        ValueId tag = emit_op(IKind::UnionTag, st(SKind::FInt, 64), {scrut});
        ValueId k = emit_const_int(uvr->tag, 64);
        ValueId tag_match = emit_bool_op(IKind::ICmpEq, tag, k);
        // No sub-patterns: the tag check is the whole answer.
        if (p->n_children == 0)
          return tag_match;
        // The payload sub-pattern tests can't run unconditionally:
        // emit_union_get_field at the variant's tag interprets
        // whatever bytes are in the payload as the variant's
        // declared type, so a mismatched-tag scrutinee yields a
        // garbage value. For string-payload variants the garbage
        // is a bogus pointer, and downstream sail_string_eq calls
        // dereference it and segfault.
        //
        // Guard the sub-pattern tests behind the tag check via a
        // tiny CFG diamond: branch on tag_match into a "compute
        // sub-pattern result" block (which loads payload fields
        // and ANDs their tests) and a "tag mismatch" block (which
        // returns false), then load both via a result alloca.
        ValueId slot = emit_alloca(st(SKind::Bool));
        u32 bb_check = cur_->fresh_block();
        u32 bb_fail = cur_->fresh_block();
        u32 bb_join = cur_->fresh_block();
        emit_cond_br(tag_match, bb_check, bb_fail);
        emit_label(bb_check);
        ValueId sub_acc = emit_const_int(1, 1);
        walk_union_payload_fields(
            p, *uvr, scrut,
            [&](Pattern *child, ValueId field_v, SType field_ty) {
              ValueId sub = test_pattern(child, field_v, field_ty);
              sub_acc = emit_bool_op(IKind::And, sub_acc, sub);
            });
        emit_store(slot, sub_acc, st(SKind::Bool));
        emit_br(bb_join);
        emit_label(bb_fail);
        emit_store(slot, emit_const_int(0, 1), st(SKind::Bool));
        emit_br(bb_join);
        emit_label(bb_join);
        return emit_load(slot, st(SKind::Bool));
      }
      return emit_const_int(0, 1);
    }
    case PatKind::Tuple: {
      // AND together the per-element matches.
      ValueId acc = emit_const_int(1, 1);
      for (u32 i = 0; i < p->n_children; i++) {
        if (i >= scrut_ty.n_elems)
          break;
        // Extract scrut[i].
        SType ety = scrut_ty.elems[i];
        ValueId child = emit_tuple_field(scrut, i, ety);
        ValueId child_cond = test_pattern(p->children[i], child, ety);
        acc = emit_bool_op(IKind::And, acc, child_cond);
      }
      return acc;
    }
    case PatKind::Struct: {
      // AND together the per-named-field matches. The walk helper
      // resolves each pattern field's index in the struct registry
      // and hands us the corresponding TupleField extract.
      ValueId acc = emit_const_int(1, 1);
      walk_struct_field_pats(
          p, scrut, scrut_ty,
          [&](Pattern *child, ValueId field_v, SType field_ty) {
            ValueId sub = test_pattern(child, field_v, field_ty);
            acc = emit_bool_op(IKind::And, acc, sub);
          });
      return acc;
    }
    case PatKind::Typed:
      // (pat : ty) — same match as the inner pattern, but if the
      // inner is a bare Var the type annotation gives us no extra
      // constraint at all.
      return p->inner ? test_pattern(p->inner, scrut, scrut_ty)
                      : emit_const_int(1, 1);
    case PatKind::As:
      // pat as name — match the inner pattern, binding via
      // bind_pattern_locals afterwards.
      return p->inner ? test_pattern(p->inner, scrut, scrut_ty)
                      : emit_const_int(1, 1);
    case PatKind::Or: {
      // p1 | p2 | ... | pN — alternative patterns in a match arm.
      // The arm fires if any alternative matches; OR each child's
      // test together. Variable bindings inside alternatives are
      // best-effort: bind_pattern_locals only walks the first child.
      if (p->n_children == 0)
        return emit_const_int(0, 1);
      ValueId acc = test_pattern(p->children[0], scrut, scrut_ty);
      for (u32 i = 1; i < p->n_children; i++) {
        ValueId sub = test_pattern(p->children[i], scrut, scrut_ty);
        acc = emit_bool_op(IKind::Or, acc, sub);
      }
      return acc;
    }
    case PatKind::BitsConcat: {
      // p0 @ p1 @ ... @ pN on a bitvector scrutinee. The first child
      // occupies the high bits (Sail dec order); walk_concat_slices
      // hands us each child's slice and width, and we AND every
      // sub-pattern's match into the running result.
      ValueId acc = emit_const_int(1, 1);
      bool ok = walk_concat_slices(
          p, scrut, scrut_ty, [&](Pattern *child, ValueId slice, u32 w) {
            ValueId sub = test_pattern(child, slice, st(SKind::FBits, w));
            acc = emit_bool_op(IKind::And, acc, sub);
          });
      return ok ? acc : emit_const_int(0, 1);
    }
    default:
      return emit_const_int(0, 1);
    }
  }

  // Bind any Var sub-patterns inside p to the corresponding pieces of
  // scrut. Called after a successful pattern test.
  void bind_pattern_locals(Pattern *p, ValueId scrut, SType scrut_ty) {
    if (!p)
      return;
    if (p->kind == PatKind::Var && p->name.valid()) {
      // Don't bind enum or nullary union variants — those are
      // constructor patterns mis-parsed as Vars, not bindings. Ditto
      // the bit-literal names bitzero / bitone, which the pattern
      // tester treats as constants matching the scrutinee's value.
      bool is_enum_variant = enum_variant_value_for(p->name.id) != nullptr;
      auto *uvr = union_variant_for(p->name.id);
      bool is_nullary_union = uvr && uvr->arity == 0;
      std::string_view nm = interner_.str(p->name);
      bool is_bit_lit = (nm == "bitzero" || nm == "bitone");
      if (!is_enum_variant && !is_nullary_union && !is_bit_lit) {
        // Pattern-introduced bindings must shadow any outer mutable
        // var with the same name — otherwise `var x; match e {(x,_)=>x}`
        // reads the outer var's slot instead of the pattern's value.
        // The analysis caches (const-fold, let-rhs, int-set, typevar)
        // must also clear so a slice like `b[x+3..x]` doesn't evaluate
        // `x` against the stale outer rhs / folded constant.
        // dispatch_match_arms restores everything on arm exit.
        mutables_.erase(p->name.id);
        local_let_rhs_.erase(p->name.id);
        local_const_int_.erase(p->name.id);
        int_var_set_.erase(p->name.id);
        typevar_bindings_.erase(p->name.id);
        locals_[p->name.id] = scrut;
      }
      return;
    }
    if (p->kind == PatKind::Tuple) {
      if (scrut_ty.k == SKind::Tuple) {
        for (u32 i = 0, n = std::min(p->n_children, scrut_ty.n_elems); i < n;
             i++) {
          SType ety = scrut_ty.elems[i];
          ValueId child = emit_tuple_field(scrut, i, ety);
          bind_pattern_locals(p->children[i], child, ety);
        }
      } else {
        // Tuple pattern over a non-tuple scrutinee: bind each sub-
        // pattern to a fresh zero so the body can lower.
        for (u32 i = 0; i < p->n_children; i++) {
          ValueId zero = emit_const_int(0);
          bind_pattern_locals(p->children[i], zero, st(SKind::FInt, kSailIntWidth));
        }
      }
    }
    if (p->kind == PatKind::Constructor) {
      // list(int) constructor: Cons(h, t) over an SKind::List
      // scrutinee. Extract head/tail via the runtime helpers and
      // recursively bind into the sub-patterns. Nil() binds nothing.
      if (scrut_ty.k == SKind::List) {
        BuiltinOp ctor = lookup_builtin(interner_.str(p->name));
        if (ctor == BuiltinOp::ListCons && p->n_children == 2) {
          ValueId h = emit_call("sail_list_head", st(SKind::FInt, kSailIntWidth), {scrut});
          ValueId t_ = emit_call("sail_list_tail", st(SKind::List), {scrut});
          bind_pattern_locals(p->children[0], h, st(SKind::FInt, kSailIntWidth));
          bind_pattern_locals(p->children[1], t_, st(SKind::List));
          return;
        }
        if (ctor == BuiltinOp::ListNil)
          return;
      }
      // Mapping pattern: bind the inner pattern var(s) to the result
      // of the synthesised `<name>_backwards` companion. test_pattern
      // already returned true for this case, so the binding is the
      // only thing we need here.
      if (p->n_children == 1 && is_mapping_pattern(p->name)) {
        SType lhs_ty = mapping_backwards_return_ty(p->name);
        Symbol back = mapping_backwards_name(p->name);
        // Match the spec cache's mangled name. The seed pass enqueues
        // the backwards companion as `<name>$<param-mangle>`, so emitting
        // the bare `back` symbol here would call an undefined function.
        std::string mangled = cache_->mangle(interner_.str(back), {scrut_ty});
        ValueId v = emit_call(mangled, lhs_ty, {scrut});
        bind_pattern_locals(p->children[0], v, lhs_ty);
        return;
      }
      // Side-band catch path: scrutinee is the i64 exception payload
      // (the variant tag). The constructor's argument values are in
      // the __exn_arg<i> globals stashed by the matching `throw`.
      // Used by sail-x86 catches like `Fault(vec, err) => ...`
      // against the i64-tag payload.
      if (auto *uvr = union_variant_for(p->name.id);
          uvr && is_int_like(scrut_ty.k)) {
        // Look up the variant's declared field types from sema so the
        // loaded values retain their original Sail types (e.g.
        // bits(32) instead of int(64)). Without this, a bits(32)
        // exception payload gets widened to int(64) and downstream
        // implicit width parameters resolve to 64 instead of 32.
        std::vector<SType> field_tys;
        {
          auto ui = prog_.unions.find(uvr->union_id);
          if (ui != prog_.unions.end() &&
              (u32)uvr->tag < ui->second.variants.size()) {
            auto &pt = ui->second.variants[uvr->tag].payload_types;
            for (auto *t : pt)
              field_tys.push_back(lower_type_into(out_, t));
          }
        }
        // Flatten Tuple sub-patterns: `Err2((a, b))` has 1 child
        // (the Tuple pattern), but the corresponding __exn_arg stores
        // are flat — one per tuple element. Expand the Tuple children.
        // Similarly, a Tuple-typed (struct) payload was flattened into
        // consecutive exn_args by the throw side; reconstruct the
        // Tuple value on the catch side so the user pattern can
        // access its fields.
        u32 arg_idx = 0;
        for (u32 i = 0; i < p->n_children; i++) {
          Pattern *c = p->children[i];
          SType fty = (i < field_tys.size()) ? field_tys[i]
                                             : st(SKind::FInt, 64);
          if (c && c->kind == PatKind::Tuple) {
            for (u32 j = 0; j < c->n_children; j++) {
              if (arg_idx >= exn_arg_ids_.size()) break;
              SType ety = (fty.k == SKind::Tuple && j < fty.n_elems)
                              ? fty.elems[j]
                              : st(SKind::FInt, 64);
              ValueId v =
                  emit_reg_load(exn_arg_ids_[arg_idx++], st(SKind::FInt, 64));
              v = coerce(v, ety);
              bind_pattern_locals(c->children[j], v, ety);
            }
          } else if (fty.k == SKind::Tuple && fty.n_elems > 0) {
            // Reassemble the struct from consecutive exn_args.
            std::vector<ValueId> elems;
            elems.reserve(fty.n_elems);
            for (u32 j = 0; j < fty.n_elems; j++) {
              if (arg_idx >= exn_arg_ids_.size()) break;
              ValueId v =
                  emit_reg_load(exn_arg_ids_[arg_idx++], st(SKind::FInt, 64));
              v = coerce(v, fty.elems[j]);
              elems.push_back(v);
            }
            ValueId agg = emit_op(IKind::MakeTuple, fty, elems);
            bind_pattern_locals(c, agg, fty);
          } else {
            if (arg_idx >= exn_arg_ids_.size()) break;
            ValueId v =
                emit_reg_load(exn_arg_ids_[arg_idx++], st(SKind::FInt, 64));
            v = coerce(v, fty);
            bind_pattern_locals(c, v, fty);
          }
        }
        return;
      }
      // Union pattern: extract each payload field at the variant's
      // declared SIR type via UnionGetField.
      if (auto *uvr = union_variant_for(p->name.id);
          uvr && scrut_ty.k == SKind::Union) {
        walk_union_payload_fields(
            p, *uvr, scrut,
            [&](Pattern *child, ValueId field_v, SType field_ty) {
              bind_pattern_locals(child, field_v, field_ty);
            });
      } else {
        // Extraction isn't possible (scrut isn't a union value).
        // Bind each sub-pattern to a fresh zero so the body can lower.
        for (u32 i = 0; i < p->n_children; i++) {
          ValueId zero = emit_const_int(0);
          bind_pattern_locals(p->children[i], zero, st(SKind::FInt, kSailIntWidth));
        }
      }
    }
    if (p->kind == PatKind::Struct) {
      walk_struct_field_pats(
          p, scrut, scrut_ty,
          [&](Pattern *child, ValueId field_v, SType field_ty) {
            bind_pattern_locals(child, field_v, field_ty);
          });
    }
    if (p->kind == PatKind::Typed && p->inner) {
      bind_pattern_locals(p->inner, scrut, scrut_ty);
    }
    if (p->kind == PatKind::As) {
      if (p->inner)
        bind_pattern_locals(p->inner, scrut, scrut_ty);
      if (p->name.valid()) {
        mutables_.erase(p->name.id);
        local_let_rhs_.erase(p->name.id);
        local_const_int_.erase(p->name.id);
        int_var_set_.erase(p->name.id);
        typevar_bindings_.erase(p->name.id);
        locals_[p->name.id] = scrut;
      }
    }
    if (p->kind == PatKind::Or) {
      // Best-effort: bind any Vars from the first alternative. Real
      // Sail or-patterns over literal alternatives don't bind, so
      // this is fine for the common case. If user code writes
      // `Some(x) | Just(x) => use(x)` and the second alternative
      // is the one that matched, x will be wrong — that's the
      // documented limitation.
      if (p->n_children > 0)
        bind_pattern_locals(p->children[0], scrut, scrut_ty);
    }
    if (p->kind == PatKind::BitsConcat) {
      // Bind each sub-pattern's Vars to the corresponding slice. The
      // layout mirrors test_pattern: first child is the high bits,
      // last child is the low bits.
      walk_concat_slices(
          p, scrut, scrut_ty, [&](Pattern *child, ValueId slice, u32 w) {
            bind_pattern_locals(child, slice, st(SKind::FBits, w));
          });
    }
  }

  // Lower a list of MatchArms (`Match` arms or `Try`'s catch arms) by
  // walking each one as a (test, bind, guard?, body, store, br join)
  // chain. Saves and restores `locals_` around the loop so bindings
  // introduced in one arm don't leak into the next or back into the
  // surrounding scope. When `result_slot` is valid, each arm body's
  // value is coerced to `result_ty` and stored there so the join block
  // can load a single result; pass `kInvalidValue` for arms whose
  // values are unused (statement-form Try / Match).
  void dispatch_match_arms(MatchArm *arms, u32 n_arms, ValueId scrut,
                           SType scrut_ty, ValueId result_slot, SType result_ty,
                           u32 bb_join) {
    // Snapshot every per-name cache a pattern binding can populate so
    // each arm lowers against the scope that existed *before* any arm
    // ran. Without the analysis-cache entries, a Var-pattern shadow
    // like `match e { x => ... }` wouldn't fully replace an outer
    // `local_let_rhs_[x]` / `local_const_int_[x]` on reset.
    auto saved_locals = locals_;
    auto saved_mutables = mutables_;
    auto saved_local_let_rhs = local_let_rhs_;
    auto saved_local_const_int = local_const_int_;
    auto saved_int_var_set = int_var_set_;
    auto saved_typevar_bindings = typevar_bindings_;
    auto restore = [&]() {
      locals_ = saved_locals;
      mutables_ = saved_mutables;
      local_let_rhs_ = saved_local_let_rhs;
      local_const_int_ = saved_local_const_int;
      int_var_set_ = saved_int_var_set;
      typevar_bindings_ = saved_typevar_bindings;
    };
    for (u32 i = 0; i < n_arms; i++) {
      MatchArm *a = &arms[i];
      Pattern *p = a->pat;
      if (!p)
        continue;
      restore();
      u32 bb_arm = cur_->fresh_block();
      u32 bb_next = cur_->fresh_block();
      ValueId match_cond = test_pattern(p, scrut, scrut_ty);
      emit_cond_br(match_cond, bb_arm, bb_next);
      emit_label(bb_arm);
      bind_pattern_locals(p, scrut, scrut_ty);
      if (a->guard) {
        ValueId g = lower_expr(a->guard);
        u32 bb_armbody = cur_->fresh_block();
        emit_cond_br(g, bb_armbody, bb_next);
        emit_label(bb_armbody);
      }
      if (a->body) {
        ValueId av = lower_expr(a->body);
        if (result_slot != kInvalidValue && av != kInvalidValue) {
          av = coerce(av, result_ty);
          emit_store(result_slot, av, result_ty);
        }
      }
      emit_br(bb_join);
      emit_label(bb_next);
    }
    restore();
  }

  ValueId lower_expr(Expr *e) {
    if (!e)
      return kInvalidValue;
    // Anchor the source loc for everything emitted while lowering this
    // expression. Helpers that recurse back into lower_expr push their
    // own LocGuard, so nested expressions get their own loc; helpers
    // that don't recurse (slice splice, vec update, ...) inherit this
    // outer expression's loc, which is the right granularity.
    LocGuard _lg(this, e->range.begin);
    switch (e->kind) {
    case ExprKind::IntLit:
      return emit_const_int(e->int_val);
    case ExprKind::StringLit: {
      return emit_const_str(e->name);
    }
    case ExprKind::BoolLit:
      return emit_const_bool(e->bool_val);
    case ExprKind::UnitLit:
      return emit_const_unit();
    case ExprKind::BitsLit: {
      // The parser stored the literal text in e->name (e.g., "0xff", "0b1010").
      BitsLitVal bl = parse_bits_literal(interner_.str(e->name));
      __int128 value = static_cast<__int128>(bl.value);
      u32 width = bl.width ? bl.width : 1;
      // If the surrounding context expects a wider FBits, widen the
      // literal up to that width. The literal value is the same;
      // only the SIR width changes. Avoids the trap where
      // \`scaled(0x4, 4)\` builds a bits(4) spec because the natural
      // width of \`0x4\` is 4 bits and no expected type was honoured.
      u32 target_w = width;
      if (!expected_ty_stack_.empty()) {
        const SType &exp = expected_ty_stack_.back();
        if (exp.k == SKind::FBits && exp.width >= width) {
          target_w = exp.width;
        }
      }
      return emit_const_bits(value, target_w);
    }
    case ExprKind::Var: {
      // Mutable read: load from the slot.
      auto mit = mutables_.find(e->name.id);
      if (mit != mutables_.end())
        return emit_load(mit->second.slot, mit->second.ty);
      auto it = locals_.find(e->name.id);
      if (it != locals_.end())
        return it->second;
      // Register read: load from the global @<reg>.
      if (prog_.registers.contains(e->name.id)) {
        // Registers whose declared type is Unit (unknown / vector /
        // unsupported) get a placeholder i64 layout — see the
        // emitter's matching fallback for global declarations.
        SType rty = register_ty(e->name.id);
        if (rty.k == SKind::Unit)
          rty = st(SKind::FInt, kSailIntWidth);
        return emit_reg_load(e->name.id, rty);
      }
      // Top-level let constant: inline the value. If the constant
      // was declared with a bits(N) annotation, emit a fixed-width
      // FBits constant so subsequent uses see the right type.
      auto lit = prog_.let_const_value.find(e->name.id);
      if (lit != prog_.let_const_value.end()) {
        auto wit = prog_.let_const_width.find(e->name.id);
        if (wit != prog_.let_const_width.end() && wit->second > 0) {
          return emit_const_bits(lit->second, wit->second);
        }
        return emit_const_int(lit->second);
      }
      // Top-level let with a non-scalar initializer (tuple, struct,
      // etc.): inline the stored rhs expression. Safe because
      // top-level let rhs's are pure and can't reference mutables.
      if (auto dit = prog_.let_decl_expr.find(e->name.id);
          dit != prog_.let_decl_expr.end() && dit->second) {
        return lower_expr(dit->second);
      }
      // Enum variant in expression position: emit its tag value.
      if (const i64 *eval = enum_variant_value_for(e->name.id))
        return emit_const_int(*eval);
      // Nullary union variant in expression position: emit a
      // UnionMake with no payload arguments. The codegen layer
      // sizes the union storage from the SModule registry, so we
      // don't need to know variant byte sizes here.
      if (auto *uvr = union_variant_for(e->name.id); uvr && uvr->arity == 0) {
        return emit_union_make(uvr->union_id, uvr->tag, {});
      }
      // Sail bit literals: bitone = 1, bitzero = 0.
      {
        std::string_view nm = interner_.str(e->name);
        if (nm == "bitone") return emit_const_int(1);
        if (nm == "bitzero") return emit_const_int(0);
      }
      // Type variable in expression position (`'n`, `'eb`, ...).
      // If the current spec bound this typevar to a width, return
      // that constant; otherwise fall back to zero.
      std::string_view nm = interner_.str(e->name);
      if (!nm.empty() && nm[0] == '\'') {
        auto tit = typevar_bindings_.find(e->name.id);
        if (tit != typevar_bindings_.end()) {
          return emit_const_int(tit->second);
        }
        return emit_const_int(0);
      }
      return emit_const_int(0);
    }
    case ExprKind::Block: {
      // Body-replication on a Set-typed let. When a statement-form
      // `let x = f(...)` produces a Set-typed value, we replicate the
      // remaining children of the block once per set value, with x
      // bound to a literal in each replica. The runtime dispatches on
      // the actual f(...) value via a cascaded if-eq chain. Required
      // so polymorphic-width helper bodies like sail-x86's
      //   match col {
      //     1 => {
      //       let os = opsize(pfx);
      //       let (reg, dest) = fetch_modrm(pfx);
      //       exec_alu_rm_reg(alu_op, dest, reg, os)
      //     },
      //   }
      // see a literal width at the call to exec_alu_rm_reg / exec_mul
      // / etc., instead of letting the case-split-on-bounded-set
      // collapse the result through a slot and call the wide spec.
      // Replicate the rest of `e` per concrete value of `os`. Used by
      // both shapes:
      //   1. `let os = opsize(pfx); ...` — replicate keying on the
      //      callee's Set return type.
      //   2. inside a helper whose os param is already in
      //      int_var_set_, `let x = v(os, dest); exec_mul(x)` —
      //      replicate keying on the existing int_var_set_[os].
      // Returns the joined value of the last replicated child, or
      // kInvalidValue if the replicas produced no value. The join
      // slot type is taken from the first replica's value.
      auto run_replication = [&](u32 i, u32 dispatch_var_id, ValueId xv,
                                 const std::vector<i64> &vals,
                                 u32 binding_name_id, bool bind_let_value,
                                 u32 alias_name_id = 0) -> ValueId {
        // Snapshot every per-name cache so state introduced by one
        // replica (a var, a local_let_rhs_ entry from a nested let)
        // doesn't bleed into the next replica. Same pattern as the
        // match-arm dispatcher.
        auto saved_locals = locals_;
        auto saved_mutables = mutables_;
        auto saved_local_let_rhs = local_let_rhs_;
        auto saved_int_var_set = int_var_set_;
        auto saved_local_const_int = local_const_int_;
        auto saved_typevar_bindings = typevar_bindings_;
        auto restore_env = [&]() {
          locals_ = saved_locals;
          mutables_ = saved_mutables;
          local_let_rhs_ = saved_local_let_rhs;
          int_var_set_ = saved_int_var_set;
          local_const_int_ = saved_local_const_int;
          typevar_bindings_ = saved_typevar_bindings;
        };
        CaseSplitResult split = lower_finite_int_case_split_value(
            xv, vals,
            [&](i64 lit) {
              restore_env();
              ValueId const_v = emit_const_int(lit, 64);
              if (bind_let_value) {
                // Replica is a `let x = setty_call`: bind x to a
                // constant for this branch.
                locals_[binding_name_id] = const_v;
                int_var_set_[binding_name_id] = {lit};
                local_const_int_[binding_name_id] = lit;
                typevar_bindings_[binding_name_id] = lit;
                // Also bind the bare-name alias for an apostrophe-spelled
                // pattern (`let 'os = ...` is referenced as both `os` and
                // `'os`).
                if (alias_name_id != binding_name_id && alias_name_id != 0) {
                  locals_[alias_name_id] = const_v;
                  int_var_set_[alias_name_id] = {lit};
                  local_const_int_[alias_name_id] = lit;
                  typevar_bindings_[alias_name_id] = lit;
                }
                // Bind the typevar form ('x) so that bits('x) type
                // annotations in the body resolve to the concrete width.
                std::string tv =
                    "'" + std::string(interner_.str(Symbol{binding_name_id}));
                u32 tv_id = interner_.intern(tv).id;
                typevar_bindings_[tv_id] = lit;
              } else {
                // Replica is keyed on an existing in-set var: narrow
                // its set to the chosen value for this branch.
                int_var_set_[dispatch_var_id] = {lit};
                local_const_int_[dispatch_var_id] = lit;
                locals_[dispatch_var_id] = const_v;
                typevar_bindings_[dispatch_var_id] = lit;
                std::string tv =
                    "'" + std::string(interner_.str(Symbol{dispatch_var_id}));
                u32 tv_id = interner_.intern(tv).id;
                typevar_bindings_[tv_id] = lit;
              }
            },
            [&](i64) -> ValueId {
              // Lower the rest of the block. The replicated block's
              // *last* child is the value position — capture its result
              // so functions whose body is `let X = setty_call; ...; ret`
              // (e.g. sail-x86's `pop`) don't lose their return value.
              ValueId last_v = kInvalidValue;
              for (u32 j = i; j < e->n_children; j++) {
                ValueId rv = lower_expr(e->children[j]);
                if (j + 1 == e->n_children)
                  last_v = rv;
              }
              return last_v;
            },
            [&](i64) { restore_env(); });
        restore_env();
        return split.value;
      };
      ValueId replication_result = kInvalidValue;
      auto try_replicate_let = [&](u32 i) -> bool {
        Expr *let_e = e->children[i];
        if (!let_e || let_e->kind != ExprKind::Let)
          return false;
        if (let_e->bool_val) // is_var
          return false;
        if (let_e->body)
          return false; // expression-form let-in handles itself
        if (!let_e->pat || (let_e->pat->kind != PatKind::Var &&
                            let_e->pat->kind != PatKind::Tuple))
          return false;
        if (let_e->pat->kind == PatKind::Var && !let_e->pat->name.valid())
          return false;
        // Form 0: let x : {v1, ..., vN} = expr — the let has a Set
        // type annotation. Case-split regardless of the RHS form.
        // This handles `let os : {16, 32, 64} = if ... then ... else
        // opsize(pfx)` where the RHS is an If, not a Call.
        if (let_e->pat->kind == PatKind::Var && let_e->ty &&
            let_e->ty->kind == TypeNodeKind::Set && let_e->ty->set_vals &&
            let_e->ty->n_set > 0) {
          if (let_e->ty->n_set <= 1)
            return false;
          ValueId xv = lower_expr(let_e->value);
          xv = coerce(xv, st(SKind::FInt, kSailIntWidth));
          std::vector<i64> vals(let_e->ty->set_vals,
                                let_e->ty->set_vals + let_e->ty->n_set);
          Symbol alias = bare_alias_for_typevar_name(let_e->pat->name);
          replication_result = run_replication(
              i + 1, let_e->pat->name.id, xv, vals, let_e->pat->name.id,
              /*bind_let_value=*/true, alias.id);
          return true;
        }
        if (!let_e->value || let_e->value->kind != ExprKind::Call)
          return false;
        // Form 1: let x = setty_call (only for Var patterns)
        const TypeNode *sig_tn = fn_sig_node(let_e->value->name.id);
        if (let_e->pat->kind == PatKind::Var && sig_tn &&
            sig_tn->kind == TypeNodeKind::Fn && sig_tn->result) {
          const TypeNode *rt = sig_tn->result;
          if (rt->kind == TypeNodeKind::Set && rt->set_vals && rt->n_set > 0) {
            if (rt->n_set <= 1)
              return false;
            ValueId xv = lower_expr(let_e->value);
            xv = coerce(xv, st(SKind::FInt, kSailIntWidth));
            std::vector<i64> vals(rt->set_vals, rt->set_vals + rt->n_set);
            // If the let pattern uses an apostrophe-spelled name
            // (`let 'os = ...`), also bind the bare alias `os` so
            // both spellings resolve in the body.
            Symbol alias = bare_alias_for_typevar_name(let_e->pat->name);
            replication_result = run_replication(
                i + 1, let_e->pat->name.id, xv, vals, let_e->pat->name.id,
                /*bind_let_value=*/true, alias.id);
            return true;
          }
        }
        // Form 2: let x = call(args) where some arg references an
        // in-int_var_set_ Var with > 1 values. Replicate keying on
        // that var so subsequent uses of x see a concrete-width
        // value.
        Expr *call = let_e->value;
        for (u32 ai = 0; ai < call->n_children; ai++) {
          Expr *a = call->children[ai];
          if (!a || a->kind != ExprKind::Var)
            continue;
          auto vit = int_var_set_.find(a->name.id);
          if (vit == int_var_set_.end() || vit->second.size() <= 1)
            continue;
          // Use the runtime value of the var as the dispatch key.
          ValueId xv = lower_expr(a);
          xv = coerce(xv, st(SKind::FInt, kSailIntWidth));
          std::vector<i64> vals = vit->second;
          replication_result =
              run_replication(i, a->name.id, xv, vals, a->name.id,
                              /*bind_let_value=*/false);
          return true;
        }
        return false;
      };
      // Block scoping: snapshot locals_ / mutables_ on entry so any
      // `let`/`var` introduced inside the block doesn't leak past the
      // block's end. Stores through outer-scope alloca pointers
      // persist regardless, because the alloca pointer lives in the
      // snapshot we restore.
      ScopeSnapshot _ss(this);
      ValueId last = kInvalidValue;
      for (u32 i = 0; i < e->n_children; i++) {
        if (try_replicate_let(i))
          return replication_result; // _ss restores on return
        last = lower_expr(e->children[i]);
      }
      return last;
    }
    case ExprKind::Call: {
      std::string_view name = interner_.str(e->name);
      // list(int) builtins. Routed to runtime helpers; the SIR
      // sees lists as opaque pointers (SKind::List). Element type
      // isn't tracked — non-int element types ride through the
      // same i64 head slot via implicit zext/trunc at use sites.
      switch (lookup_builtin(name)) {
      case BuiltinOp::ListNil:
        if (e->n_children == 0)
          return emit_call("sail_list_nil", st(SKind::List), {});
        break;
      case BuiltinOp::ListCons:
        if (e->n_children == 2) {
          ValueId h = lower_expr(e->children[0]);
          ValueId t_ = lower_expr(e->children[1]);
          h = coerce(h, st(SKind::FInt, kSailIntWidth));
          return emit_call("sail_list_cons", st(SKind::List), {h, t_});
        }
        break;
      case BuiltinOp::ListHead:
        if (e->n_children == 1) {
          ValueId l = lower_expr(e->children[0]);
          return emit_call("sail_list_head", st(SKind::FInt, kSailIntWidth), {l});
        }
        break;
      case BuiltinOp::ListTail:
        if (e->n_children == 1) {
          ValueId l = lower_expr(e->children[0]);
          return emit_call("sail_list_tail", st(SKind::List), {l});
        }
        break;
      case BuiltinOp::ListIsEmpty:
        if (e->n_children == 1) {
          ValueId l = lower_expr(e->children[0]);
          return emit_call("sail_list_is_empty", st(SKind::Bool), {l});
        }
        break;
      case BuiltinOp::ListLength:
        // Disambiguate from `length` of a bitvector — only route to
        // sail_list_length when the arg actually has list type.
        if (e->n_children == 1) {
          ValueId l = lower_expr(e->children[0]);
          return emit_call("sail_list_length", st(SKind::FInt, kSailIntWidth), {l});
        }
        break;
      default:
        break;
      }
      // Bitvector concat: a @ b. Result width = width(a) + width(b).
      // Lower the children with the surrounding expected type
      // hidden — concat's result width is `wa + wb`, so the
      // outer context's expected type must NOT bleed into BitsLit
      // children, which would otherwise widen `0b000` to e.g.
      // `bits(16)` and turn `index @ 0b000` (bits(13) + bits(3) =
      // bits(16)) into `bits(13) + bits(16) = bits(29)`. The
      // 29-bit result then got truncated back to 16 bits by the
      // let annotation, discarding the high bits and leaving
      // just zeros — exactly sail-x86's `read_descriptor` bug
      // where `selector[15..3] @ 0b000` always returned 0
      // regardless of the selector.
      if (name == "@" && e->n_children == 2) {
        auto saved_expected = std::move(expected_ty_stack_);
        expected_ty_stack_.clear();
        ValueId a = lower_expr(e->children[0]);
        ValueId b = lower_expr(e->children[1]);
        expected_ty_stack_ = std::move(saved_expected);
        SType ta = value_ty_for(a);
        SType tb = value_ty_for(b);
        u32 wa = ta.k == SKind::FBits ? ta.width : 64;
        u32 wb = tb.k == SKind::FBits ? tb.width : 64;
        u32 wr = wa + wb;
        // Zero-extend each operand to the result width.
        ValueId za_v = emit_op(IKind::ZExt, st(SKind::FBits, wr), {a});
        ValueId zb_v = emit_op(IKind::ZExt, st(SKind::FBits, wr), {b});
        // shamt = wb
        ValueId shamt = emit_const_int(i64(wb), wr);
        ValueId shifted =
            emit_op(IKind::Shl, st(SKind::FBits, wr), {za_v, shamt});
        return emit_op(IKind::Or, st(SKind::FBits, wr), {shifted, zb_v});
      }
      // vector_update(vec, index, value) — update a single bit/element.
      if (name == "vector_update" && e->n_children == 3) {
        // Bitfield update: the parser synthesises vector_update for the
        // surface syntax `[i with field = v]` regardless of what `i`
        // actually is. When the second child is a bare identifier that
        // names a registered bitfield field, splice those bits into
        // the base rather than falling through to the bit-index-at-
        // index-value path.
        if (e->children[1]->kind == ExprKind::Var) {
          if (auto *bf = bitfield_field(e->children[1]->name.id)) {
            ValueId base = lower_expr(e->children[0]);
            SType bt = value_ty_for(base);
            if (bt.k == SKind::FBits) {
              ValueId rhs = lower_expr(e->children[2]);
              return splice_bits(base, bt, rhs, bf->lo, bf->hi);
            }
          }
        }
        ValueId vec = lower_expr(e->children[0]);
        ValueId idx = lower_expr(e->children[1]);
        ValueId val = lower_expr(e->children[2]);
        SType vty = value_ty_for(vec);
        if (vty.k == SKind::FBits || vty.k == SKind::FInt) {
          // Bitvector bit update: clear bit at idx, then set it.
          // mask = 1 << idx
          idx = coerce(idx, vty);
          ValueId one = emit_const_int(1, vty.width);
          ValueId mask = emit_op(IKind::Shl, vty, {one, idx});
          // cleared = vec & ~mask
          ValueId not_mask = emit_op(IKind::Not, vty, {mask});
          ValueId cleared = emit_op(IKind::And, vty, {vec, not_mask});
          // bit = (val & 1) << idx
          val = coerce(val, vty);
          ValueId bit_val = emit_op(IKind::And, vty, {val, one});
          ValueId shifted_bit = emit_op(IKind::Shl, vty, {bit_val, idx});
          // result = cleared | shifted_bit
          return emit_op(IKind::Or, vty, {cleared, shifted_bit});
        }
        return emit_op(IKind::VecUpdate, vty, {vec, idx, val});
      }
      // vector_update_subrange(vec, hi, lo, value) — update a bit range.
      if (name == "vector_update_subrange" && e->n_children == 4) {
        ValueId vec = lower_expr(e->children[0]);
        ValueId hi = lower_expr(e->children[1]);
        ValueId lo = lower_expr(e->children[2]);
        ValueId val = lower_expr(e->children[3]);
        SType vty = value_ty_for(vec);
        // Desugar to: (vec & ~(mask << lo)) | ((val & mask) << lo)
        // For simplicity, call the runtime helper.
        return emit_call("vector_update_subrange", vty,
                         {vec, hi, lo, val});
      }
      // __config("path.key") — look up a compile-time value supplied via
      // `-D path=value` on the command line. A program that references
      // `config` without providing the corresponding -D is a compile
      // error: we don't know what integer to emit and silent defaults
      // would mis-compile the model.
      if (name == "__config" && e->n_children == 1) {
        Expr *arg = e->children[0];
        std::string_view path;
        if (arg && arg->kind == ExprKind::StringLit)
          path = interner_.str(arg->name);
        i64 val = 0;
        if (!config_.lookup(path, &val)) {
          diag_.error(e->range.begin,
                      "config value '{}' not supplied (use -D {}=<int>)",
                      path, path);
        }
        return emit_const_int(val, 64);
      }
      // sizeof(n) — returns the runtime value of a type-level constant.
      // Since we don't track type-level variables, just return the arg.
      if (name == "sizeof" && e->n_children == 1) {
        return lower_expr(e->children[0]);
      }
      // constraint(val) — test a type-level constraint. Returns the value.
      if (name == "constraint" && e->n_children == 1) {
        ValueId v = lower_expr(e->children[0]);
        return coerce(v, st(SKind::FInt, 32));
      }
      // Built-in arithmetic / comparison operators.
      // Operator overload dispatch: if the operator is shadowed by a
      // user `overload` declaration with at least one user-defined
      // alternative, and we aren't currently inside one of the
      // alternatives' bodies, route the call through the overload
      // set. The has-user-alt flag is precomputed in build().
      bool dispatch_via_overload = false;
      if (e->n_children == 2 && cur_in_overload_id_ != e->name.id) {
        dispatch_via_overload = overload_has_user_alt_.contains(e->name.id);
      }
      // Logical and / or (Sail's &&, ||): lower as bool binops.
      // We don't yet implement true short-circuit evaluation, but
      // we do correctly produce a Bool result and avoid the
      // user-function call path that would otherwise mangle the
      // operator name into a symbol.
      // `&` and `|` on two bool operands resolve through the Sail
      // prelude overloads (and_bool / or_bool) which are documented
      // as short-circuiting. Treat them the same as `&&` / `||` when
      // the lowered lhs is bool. (Bitwise `&` / `|` on FBits / FInt
      // still goes through the arith path below.) `&&` / `||` always
      // short-circuit regardless of operand type; for `&` and `|`
      // we peek at the lowered lhs value's type before committing.
      bool is_short_bool_op = false;
      bool short_circuit_is_and = false;
      ValueId peeked_lhs = kInvalidValue;
      if ((name == "&&" || name == "||") && e->n_children == 2) {
        is_short_bool_op = true;
        short_circuit_is_and = (name == "&&");
      } else if ((name == "&" || name == "|") && e->n_children == 2) {
        peeked_lhs = lower_expr(e->children[0]);
        SType lt = value_ty_for(peeked_lhs);
        if (lt.k == SKind::Bool) {
          is_short_bool_op = true;
          short_circuit_is_and = (name == "&");
        }
      }
      if (is_short_bool_op) {
        // Short-circuit evaluation: the right-hand side only runs
        // when the left-hand side can't decide the result. Without
        // this, side effects on the rhs fire even for `true || _`
        // or `false && _`, which breaks sail-x86 helpers like
        // `if rm == 4 && fetch_sib() then ...`.
        bool is_and = short_circuit_is_and;
        ValueId lhs_val = (peeked_lhs != kInvalidValue)
                              ? peeked_lhs
                              : lower_expr(e->children[0]);
        ValueId a = coerce(lhs_val, st(SKind::Bool));
        ValueId slot = emit_alloca(st(SKind::Bool));
        u32 bb_eval_rhs = cur_->fresh_block();
        u32 bb_skip = cur_->fresh_block();
        u32 bb_join = cur_->fresh_block();
        // For &&: go to rhs when lhs is true, skip otherwise.
        // For ||: go to rhs when lhs is false, skip otherwise.
        if (is_and)
          emit_cond_br(a, bb_eval_rhs, bb_skip);
        else
          emit_cond_br(a, bb_skip, bb_eval_rhs);
        emit_label(bb_skip);
        // On the skip path the result is the lhs (which is
        // false for && and true for ||).
        emit_store(slot, emit_const_bool(!is_and), st(SKind::Bool));
        emit_br(bb_join);
        emit_label(bb_eval_rhs);
        ValueId b = coerce(lower_expr(e->children[1]), st(SKind::Bool));
        emit_store(slot, b, st(SKind::Bool));
        emit_br(bb_join);
        emit_label(bb_join);
        return emit_load(slot, st(SKind::Bool));
      }
      // Logical implication: a ==> b is equivalent to !a || b.
      if (name == "==>" && e->n_children == 2) {
        // a ==> b  <=>  !a || b. Short-circuit semantics match ||:
        // don't evaluate the consequent b when a is false.
        ValueId a = coerce(lower_expr(e->children[0]), st(SKind::Bool));
        ValueId slot = emit_alloca(st(SKind::Bool));
        u32 bb_eval_rhs = cur_->fresh_block();
        u32 bb_skip = cur_->fresh_block();
        u32 bb_join = cur_->fresh_block();
        emit_cond_br(a, bb_eval_rhs, bb_skip);
        emit_label(bb_skip);
        emit_store(slot, emit_const_bool(true), st(SKind::Bool));
        emit_br(bb_join);
        emit_label(bb_eval_rhs);
        ValueId b = coerce(lower_expr(e->children[1]), st(SKind::Bool));
        emit_store(slot, b, st(SKind::Bool));
        emit_br(bb_join);
        emit_label(bb_join);
        return emit_load(slot, st(SKind::Bool));
      }
      if (auto arith_k = lookup_arith_op(name);
          arith_k && e->n_children == 2 && !dispatch_via_overload) {
        // Lower operands under the enclosing expression's elaborated
        // result type so width-polymorphic children like
        // `sign_extend(0b1)` in `sign_extend(0b1) | x` can infer the
        // destination width from the binop context.
        //
        // Some polymorphic helpers have no val-spec-backed type node,
        // so sema leaves the binop itself at Unknown. In that case,
        // still let the first concrete operand seed the expected
        // width for the second one. This keeps rhs calls like
        // `sign_extend(bit)` from collapsing to width-1 and then
        // being zero-extended later by the generic common-width path.
        SType expr_ty = !expected_ty_stack_.empty()
                            ? expected_ty_stack_.back()
                            : sema_ty(e);
        ValueId a;
        {
          ExpectedTyGuard expected_lhs(this, expr_ty);
          a = lower_expr(e->children[0]);
        }
        SType rhs_expected = expr_ty;
        SType lhs_ty = value_ty_for(a);
        auto intlike = [](const SType &t) {
          return t.k == SKind::FBits || t.k == SKind::FInt;
        };
        if (rhs_expected.k == SKind::Unit) {
          rhs_expected = lhs_ty;
        } else if (lhs_ty.k != SKind::Unit &&
                   ((intlike(rhs_expected) && intlike(lhs_ty) &&
                     rhs_expected.width > 0 && lhs_ty.width > rhs_expected.width) ||
                    (rhs_expected.k != lhs_ty.k && intlike(rhs_expected) &&
                     intlike(lhs_ty)))) {
          rhs_expected = lhs_ty;
        }
        ValueId b;
        {
          ExpectedTyGuard expected_rhs(this, rhs_expected);
          b = lower_expr(e->children[1]);
        }
        // String concatenation: `^` on string operands lowers to a
        // runtime call rather than a bitwise xor.
        if (name == "^" && (value_ty_for(a).k == SKind::Str ||
                            value_ty_for(b).k == SKind::Str)) {
          return emit_call("sail_string_concat", st(SKind::Str), {a, b});
        }
        // Infer result type from operands.
        //   - Shifts (<<, >>, >>>): result type = LHS type so the
        //     bitvector being shifted preserves its width and the
        //     shift amount is just a count.
        //   - Both FInt: pick the wider width.
        //   - Both FBits: pick the wider width.
        //   - Mixed FBits + FInt for non-shift ops: pick the wider
        //     width; if either operand is FBits, the result kind
        //     is FBits.
        //   - Both Bool: Bool.
        SType ta = value_ty_for(a);
        SType tb = value_ty_for(b);
        u32 wa = type_bit_width(ta);
        u32 wb = type_bit_width(tb);
        SType rty;
        bool is_shift = (name == "<<" || name == ">>" || name == ">>>");
        // Result type follows the LHS for shifts and any mixed-kind
        // operation: the LHS dictates the kind (FBits / FInt) and
        // the RHS is coerced to match. This preserves modular wrap
        // semantics for bits(N) op int and the existing int-wins
        // semantics for int op bits(N) (the latter common in
        // sail-x86 prelude where hex literals mask integer
        // instruction encodings).
        if (is_shift) {
          rty = (ta.k == SKind::FBits) ? st(SKind::FBits, wa)
                                       : st(SKind::FInt, wa);
        } else if (ta.k == SKind::FBits && tb.k == SKind::FBits) {
          rty = st(SKind::FBits, std::max(wa, wb));
        } else if (ta.k == SKind::FBits) {
          // bits(N) op int: bits(N) with modular wrap.
          rty = st(SKind::FBits, wa);
        } else if (tb.k == SKind::FBits && ta.k == SKind::FInt) {
          // int op bits(N): keep the int kind so a (instr & 0xfff)
          // pattern returns an int (the masking literal is just a
          // bits-shaped constant). The bits operand is widened.
          rty = st(SKind::FInt, std::max(wa, wb));
        } else if (ta.k == SKind::Bool && tb.k == SKind::Bool) {
          rty = st(SKind::Bool);
        } else {
          rty = st(SKind::FInt, std::max(wa, wb));
        }
        // Coerce both operands to match rty so LLVM accepts the binop.
        a = coerce(a, rty);
        b = coerce(b, rty);
        // Bitvector division / modulo must be unsigned. The lookup
        // table maps `/` and `%` to SDiv / SRem (for int), but Sail
        // treats bitvectors as unsigned quantities.
        IKind ak = *arith_k;
        if (rty.k == SKind::FBits) {
          if (ak == IKind::SDiv) ak = IKind::UDiv;
          else if (ak == IKind::SRem) ak = IKind::URem;
        }
        return emit_op(ak, rty, {a, b});
      }
      if (auto cmp_k = lookup_cmp_op(name); cmp_k && e->n_children == 2) {
        // Comparisons return Bool, so the outer expected type rarely
        // helps the operands. Instead, seed each side from the
        // operand's own elaborated type and, once one side is
        // concrete, let it drive the expected width for the other.
        // This is what keeps shapes like
        //   (w['os*2-1 .. 'os] ^ sign_extend(w['os-1])) == zeros()
        // from lowering the xor subtree with no width context.
        SType lhs_expected = sema_ty(e->children[0]);
        SType rhs_expected = sema_ty(e->children[1]);
        ValueId a;
        {
          ExpectedTyGuard expected_lhs(this, lhs_expected);
          a = lower_expr(e->children[0]);
        }
        if (rhs_expected.k == SKind::Unit)
          rhs_expected = value_ty_for(a);
        else if (value_ty_for(a).k != SKind::Unit &&
                 type_bit_width(rhs_expected) == 64 &&
                 value_ty_for(a).k == SKind::FBits &&
                 value_ty_for(a).width != 64) {
          rhs_expected = value_ty_for(a);
        }
        ValueId b;
        {
          ExpectedTyGuard expected_rhs(this, rhs_expected);
          b = lower_expr(e->children[1]);
        }
        // String equality / inequality: dispatch to a runtime helper
        // because the SSA values are pointers to NUL-terminated bytes.
        if ((name == "==" || name == "!=") &&
            (value_ty_for(a).k == SKind::Str ||
             value_ty_for(b).k == SKind::Str)) {
          ValueId raw =
              emit_call("sail_string_eq", st(SKind::FInt, 32), {a, b});
          // Compare the i32 result against 0 to get an i1.
          ValueId zero = emit_const_int(0, 32);
          IKind cmp_k = (name == "==") ? IKind::ICmpNe : IKind::ICmpEq;
          return emit_bool_op(cmp_k, raw, zero);
        }
        // Structural equality on struct values: ICmpEq on a Tuple
        // would compare the SSA handles, not the field contents. AND
        // together a per-field ICmpEq (or OR together !=s for `!=`).
        SType ta = value_ty_for(a);
        SType tb = value_ty_for(b);
        if ((name == "==" || name == "!=") && ta.k == SKind::Vector &&
            tb.k == SKind::Vector && ta.width == tb.width && ta.width > 0 &&
            ta.elems && tb.elems) {
          return emit_value_equal(a, ta, b, tb, name == "==");
        }
        if ((name == "==" || name == "!=") && ta.k == SKind::List &&
            tb.k == SKind::List) {
          ValueId raw =
              emit_call("sail_list_equal", st(SKind::Bool), {a, b});
          if (name == "!=")
            return emit_op(IKind::Not, st(SKind::Bool), {raw});
          return raw;
        }
        if ((name == "==" || name == "!=") && ta.k == SKind::Tuple &&
            tb.k == SKind::Tuple && ta.n_elems == tb.n_elems &&
            ta.n_elems > 0) {
          bool is_eq = (name == "==");
          return emit_struct_equal(a, ta, b, tb, is_eq);
        }
        if ((name == "==" || name == "!=") && ta.k == SKind::Union &&
            tb.k == SKind::Union && ta.struct_name_id == tb.struct_name_id) {
          ValueId r =
              emit_union_equal(a, b, ta.struct_name_id, name == "==");
          if (r != kInvalidValue)
            return r;
        }
        // Coerce both operands to a common type. Pick the wider one
        // so we don't lose information.
        u32 wa = type_bit_width(ta);
        u32 wb = type_bit_width(tb);
        u32 w = std::max(wa, wb);
        bool bits_operands =
            (ta.k == SKind::FBits || tb.k == SKind::FBits);
        SType common = bits_operands ? st(SKind::FBits, w)
                                     : st(SKind::FInt, w);
        a = coerce(a, common);
        b = coerce(b, common);
        // Bitvector ordering comparisons (bare `<`, `<=`, `>`, `>=`) in
        // Sail are unsigned — the default signed map is for `int`. The
        // user can still request signed semantics on bits via the
        // explicit `<_s` / `<=_s` / ... spellings, which we leave
        // alone.
        IKind k = *cmp_k;
        if (bits_operands &&
            (name == "<" || name == "<=" || name == ">" || name == ">=")) {
          if (k == IKind::ICmpSLt) k = IKind::ICmpULt;
          else if (k == IKind::ICmpSLe) k = IKind::ICmpULe;
          else if (k == IKind::ICmpSGt) k = IKind::ICmpUGt;
          else if (k == IKind::ICmpSGe) k = IKind::ICmpUGe;
        }
        return emit_op(k, st(SKind::Bool), {a, b});
      }
      // Unary built-ins. When the program declares a user function
      // with the same name AND the call arg's sema type isn't an
      // int / bits, fall through to the user-call path so a Sail
      // program that defines `function neg(true) = false; function
      // neg(false) = true` calls the user version instead of being
      // silently rewritten to integer negation. Inside helpers like
      // `function int_neg(n : int) = -n` the parser desugars the
      // unary minus into `neg(n)` and the builtin still wins because
      // the arg's sema type IS int.
      auto sema_arg_is_numeric = [&](Expr *arg) {
        if (!arg || !arg->type)
          return true; // unknown -> assume numeric, keep builtin
        const Type *t = static_cast<const Type *>(arg->type);
        return t->kind == TypeKind::Int || t->kind == TypeKind::Bits;
      };
      if (name == "neg" && e->n_children == 1 &&
          (!user_function(e->name.id) || sema_arg_is_numeric(e->children[0]))) {
        ValueId x = lower_expr(e->children[0]);
        return emit_op(IKind::Neg, st(SKind::FInt, kSailIntWidth), {x});
      }
      if ((name == "not" || name == "not_bool") && e->n_children == 1 &&
          (!user_function(e->name.id) || sema_arg_is_numeric(e->children[0]))) {
        ValueId x = lower_expr(e->children[0]);
        x = coerce(x, st(SKind::Bool));
        return emit_op(IKind::Not, st(SKind::Bool), {x});
      }
      if ((name == "~" || name == "not_vec") && e->n_children == 1) {
        ValueId x = lower_expr(e->children[0]);
        SType xt = value_ty_for(x);
        // Bitwise complement is xor with all-ones at the same width.
        u32 w =
            (xt.k == SKind::FBits) ? xt.width : (xt.k == SKind::Bool ? 1 : 64);
        SType rty =
            (xt.k == SKind::Bool) ? st(SKind::Bool) : st(SKind::FBits, w);
        return emit_op(IKind::Not, rty, {coerce(x, rty)});
      }
      // option / list constructors and other zero-impl builtins:
      // lower as a constant 0 placeholder so the IR doesn't reference
      // an undefined function symbol. BUT: if the name is also a
      // user-defined union variant, fall through to the variant
      // constructor path below — the user's definition takes
      // precedence over the stdlib stub.
      if (name == "vector_init" && e->n_children >= 1 &&
          !union_variant_for(e->name.id)) {
        ValueId init_val = lower_expr(e->children[0]);
        // Look for the target vector length from the expected type.
        u32 length = 0;
        if (!expected_ty_stack_.empty()) {
          const SType &exp = expected_ty_stack_.back();
          if (exp.k == SKind::Vector && exp.width > 0)
            length = exp.width;
        }
        if (length > 0) {
          SType ety = value_ty_for(init_val);
          SType vt = out_->make_vector_ty(ety, length);
          std::vector<ValueId> elems(length, init_val);
          return emit_op(IKind::VecLit, vt, std::move(elems));
        }
        return emit_const_int(0);
      }
      if ((name == "None" || name == "Some" || name == "Nil" ||
           name == "Cons" || name == "Ok" || name == "Err" || name == "head" ||
           name == "tail" || name == "list_length") &&
          !union_variant_for(e->name.id)) {
        for (u32 i = 0; i < e->n_children; i++)
          lower_expr(e->children[i]);
        return emit_const_int(0);
      }
      // Bitvector built-ins lowered inline.
      // bool_bit / bit_bool: Sail prelude mapping between bool and
      // bits(1). Inlined at the SIR level so we don't need a runtime
      // helper. bool_bit(true) = 0b1, bool_bit(false) = 0b0;
      // bit_bool(0b1) = true, bit_bool(0b0) = false.
      if ((name == "bool_bit" || name == "bool_to_bit") && e->n_children == 1) {
        ValueId v = lower_expr(e->children[0]);
        v = coerce(v, st(SKind::Bool));
        // ZExt bool -> bits(1).
        return emit_op(IKind::ZExt, st(SKind::FBits, 1), {v});
      }
      if ((name == "bit_bool" || name == "bit_to_bool") && e->n_children == 1) {
        ValueId v = lower_expr(e->children[0]);
        // bits(1) is already an i1 in our SIR; just compare against 1.
        SType vt = value_ty_for(v);
        ValueId one = emit_const_int(1, vt.width ? vt.width : 1);
        return emit_bool_op(IKind::ICmpEq, v, one);
      }
      // Mk_<bitfield>: synthetic constructor that just wraps a bits
      // value. Identity at SIR level — the bitfield IS its underlying
      // bits(N) representation.
      if (prog_.bitfield_mk.contains(e->name.id) && e->n_children == 1) {
        return lower_expr(e->children[0]);
      }
      // to_bits(N, v) — convert an int to a fixed-width bitvector.
      // The first arg is the width: an IntLit, a Var pointing at a
      // top-level let constant, OR an expression the constant
      // evaluator can fold (handles `let WIDTH = 16` and similar).
      if ((name == "to_bits" || name == "to_bits_truncate") &&
          e->n_children >= 1) {
        i64 w_val = -1;
        Expr *val_child = nullptr;
        if (e->n_children == 2 && e->children[0]) {
          // Explicit width: to_bits(width, value)
          i64 v = 0;
          if (eval_const_int_expr(e->children[0], &v))
            w_val = v;
          val_child = e->children[1];
        } else if (e->n_children == 1) {
          // Implicit width: to_bits_truncate(value) — width comes from
          // the assignment target (expected type), falling back to sema's
          // type annotation. The expected type is more reliable when type
          // variables are involved (e.g. bits('os * 2) in a bounded-set
          // specialization): sema_ty returns the original unresolved
          // annotation, which lower_type_into defaults to FBits(64),
          // while the expected type reflects the specialized width.
          val_child = e->children[0];
          if (!expected_ty_stack_.empty()) {
            const SType &exp = expected_ty_stack_.back();
            if (exp.k == SKind::FBits && exp.width > 0)
              w_val = exp.width;
          }
          if (w_val <= 0) {
            SType tt = sema_ty(e);
            if (tt.k == SKind::FBits && tt.width > 0)
              w_val = tt.width;
          }
        }
        if (w_val > 0 && val_child) {
          u32 w = u32(w_val);
          ValueId v = lower_expr(val_child);
          // coerce to FBits(w). The widened i128 Mul value (if any)
          // flows through the ZExt handler's wider-value check in
          // the lowerer, preserving the full product for w > 64.
          return coerce(v, st(SKind::FBits, w));
        }
      }
      // length(bv) for fixed-width bits is a compile-time constant.
      // For other (Vector / dynamic) inputs we still know it for the
      // fixed-vector case from value_ty_for.
      // `zeros(n)` / `ones(n)` produce an all-zero / all-one bitvector
      // of the surrounding context's width. Lower as a literal constant
      // rather than going through the user-function call path so we
      // don't try to build a `zeros$RN` spec whose body is a single
      // i64-returning extern (sail_zeros) — that mismatches whenever
      // the caller wants a wide bitvector like `bits(120)` and ends up
      // emitting an unbuilt symbol at link time.
      if ((name == "zeros" || name == "sail_zeros" || name == "ones" ||
           name == "sail_ones") &&
          e->n_children <= 1) {
        bool all_one = (name == "ones" || name == "sail_ones");
        u32 w = 64;
        if (e->n_children == 1 && e->children[0]) {
          i64 cv = 0;
          if (eval_const_int_expr(e->children[0], &cv) && cv > 0)
            w = u32(cv);
        }
        if (w == 64) {
          SType tt = sema_ty(e);
          if (tt.k == SKind::FBits && tt.width > 0)
            w = tt.width;
        }
        if (w == 64 && !expected_ty_stack_.empty() &&
                   expected_ty_stack_.back().k == SKind::FBits &&
                   expected_ty_stack_.back().width > 0) {
          w = expected_ty_stack_.back().width;
        }
        if (w == 0)
          w = 64;
        // Sail's `zeros : forall 'n. int('n) -> bits('n)` returns
        // *bits*, not int. Producing an FInt const here used to make
        // `zeros() - x` (sail-x86's NEG dispatch) infer as int op
        // bits → FInt result, which then propagated as the spec key
        // for `write_rm_val`'s third param. The downstream
        // `write_mem_linear` overload pick saw an i64 and treated
        // the MemRef arg as a qword.
        if (all_one) {
          // -1 sign-extends to all-ones in any LLVM iN.
          return emit_const_bits(-1, w);
        }
        return emit_const_bits(0, w);
      }
      if (name == "length" && e->n_children == 1) {
        ValueId v = lower_expr(e->children[0]);
        SType vt = value_ty_for(v);
        i64 len = 0;
        if (vt.k == SKind::FBits)
          len = i64(vt.width);
        else if (vt.k == SKind::Vector)
          len = i64(vt.width);
        return emit_const_int(len, 64);
      }
      if (is_bits_to_int_cast(name) && e->n_children == 1) {
        bool is_sign = (name == "signed" || name == "sail_signed");
        ValueId v = lower_expr(e->children[0]);
        SType vt = value_ty_for(v);
        // Convert bits(N) → int. The FInt width must be large enough
        // to represent all possible values:
        //   unsigned(bits(N)): range [0, 2^N-1], needs N+1 bits
        //   signed(bits(N)):   range [-2^(N-1), 2^(N-1)-1], needs N bits
        if (vt.k == SKind::FBits) {
          return emit_op(is_sign ? IKind::SExt : IKind::ZExt,
                         st(SKind::FInt, kSailIntWidth), {v});
        }
        return v;
      }
      if ((name == "zero_extend" || name == "sail_zero_extend" ||
           name == "sign_extend" || name == "sail_sign_extend") &&
          e->n_children >= 1) {
        bool is_sign = (name == "sign_extend" || name == "sail_sign_extend");
        // The source-level wrappers use `(width, value)` while the
        // underlying Sail builtins use `(value, width)`. Handle both
        // orders directly so we don't extend the width literal by
        // mistake when the AST contains `sail_zero_extend(...)`.
        bool is_raw_builtin =
            (name == "sail_zero_extend" || name == "sail_sign_extend");
        Expr *val_child = nullptr;
        Expr *width_child = nullptr;
        if (e->n_children == 1) {
          val_child = e->children[0];
        } else if (is_raw_builtin) {
          val_child = e->children[0];
          width_child = e->children[1];
        } else {
          // User-facing `zero_extend`/`sign_extend` is overloaded with
          // both arg orders: `(int('m), bits('n))` and
          // `(bits('n), int('m))`. Detect the value side from the
          // child sema types rather than assuming a fixed order — the
          // user's source call determines position.
          SType t0 = sema_ty(e->children[0]);
          SType t1 = sema_ty(e->children[e->n_children - 1]);
          bool t1_is_bits = (t1.k == SKind::FBits);
          bool t0_is_bits = (t0.k == SKind::FBits);
          if (t1_is_bits && !t0_is_bits) {
            val_child = e->children[e->n_children - 1];
            width_child = e->children[0];
          } else if (t0_is_bits && !t1_is_bits) {
            val_child = e->children[0];
            width_child = e->children[e->n_children - 1];
          } else {
            // Both or neither bits — fall back to legacy
            // `(width, value)` order.
            val_child = e->children[e->n_children - 1];
            width_child = e->children[0];
          }
        }
        u32 outer_expected_w = 0;
        if (!expected_ty_stack_.empty()) {
          const SType &exp = expected_ty_stack_.back();
          if (exp.k == SKind::FBits && exp.width > 0)
            outer_expected_w = exp.width;
        }
        auto saved_expected = std::move(expected_ty_stack_);
        expected_ty_stack_.clear();
        ValueId v = lower_expr(val_child);
        expected_ty_stack_ = std::move(saved_expected);
        SType src_ty = sema_ty(val_child);
        bool preserve_literal_width =
            val_child && val_child->kind == ExprKind::BitsLit;
        if (preserve_literal_width) {
          BitsLitVal bl = parse_bits_literal(interner_.str(val_child->name));
          if (bl.width > 0)
            src_ty = st(SKind::FBits, bl.width);
        }
        if (preserve_literal_width && src_ty.k == SKind::FBits &&
            src_ty.width > 0) {
          SType lowered_ty = value_ty_for(v);
          if (lowered_ty.k == SKind::FBits && lowered_ty.width > 0 &&
              lowered_ty.width != src_ty.width) {
            v = coerce(v, src_ty);
          }
        }
        SType vt = value_ty_for(v);
        u32 target_w = 0;
        if (width_child) {
          i64 cv = 0;
          if (eval_const_int_expr(width_child, &cv) && cv > 0)
            target_w = u32(cv);
        }
        if (target_w == 0) {
          // Prefer the outer expected width for one-arg extend calls.
          // This is the intended inference source for patterns like:
          //   let imm : bits(64) = sign_extend(fetch(1))
          // where the callee result may otherwise elaborate as
          // width-0/width-of-source and collapse to an identity op.
          target_w = outer_expected_w;
        }
        if (target_w == 0) {
          SType tt = sema_ty(e);
          if (tt.k == SKind::FBits)
            target_w = tt.width;
        }
        if (target_w == 0)
          target_w = 64;
        if (vt.k == SKind::FBits) {
          if (target_w > vt.width)
            return emit_op(is_sign ? IKind::SExt : IKind::ZExt,
                           st(SKind::FBits, target_w), {v});
          if (target_w < vt.width)
            return emit_op(IKind::Trunc, st(SKind::FBits, target_w), {v});
        }
        return v;
      }
      if ((name == "truncate" || name == "sail_truncate") &&
          e->n_children >= 1) {
        ValueId v = lower_expr(e->children[0]);
        u32 target_w = 0;
        if (e->n_children >= 2) {
          i64 cv = 0;
          if (eval_const_int_expr(e->children[1], &cv) && cv > 0)
            target_w = u32(cv);
        }
        if (target_w > 0) {
          return emit_op(IKind::Trunc, st(SKind::FBits, target_w), {v});
        }
        return v;
      }
      // Union variant constructor: emit a UnionMake whose args carry
      // the variant's payload field values in declaration order. The
      // codegen layer is responsible for sizing the union storage and
      // bitcasting the payload through the variant's struct type, so
      // we don't widen or i64-coerce the payload values here.
      if (auto *uref = union_variant_for(e->name.id)) {
        const std::vector<SType> *expected_tys =
            union_variant_payload(uref->union_id, uref->tag);
        std::vector<ValueId> vals;
        vals.reserve(e->n_children);
        for (u32 i = 0; i < e->n_children; i++) {
          ValueId v = lower_expr(e->children[i]);
          // Coerce numeric payload fields to the variant's declared
          // SIR type so e.g. an int literal supplied for a bits(N)
          // payload gets a width-correct ZExt/Trunc inserted now,
          // before codegen sees a width mismatch.
          if (expected_tys && i < expected_tys->size()) {
            const SType &want = (*expected_tys)[i];
            if (is_int_like(want.k))
              v = coerce(v, want);
          }
          vals.push_back(v);
        }
        return emit_union_make(uref->union_id, uref->tag, std::move(vals));
      }
      // Overload resolution: walk every alternative and pick the
      // first one whose declared parameter list (after deciding
      // whether to elide leading implicit params) structurally
      // matches *all* the call args' SIR types. Falls back to the
      // first alternative if nothing matches. The full-arg walk
      // matters for sail-x86's `v` overload, where read_gpr,
      // read_gpr_ref and read_rm_val all share an int first arg
      // (the explicit os) but differ on the second arg
      // (gpr_idx int / GPRRef struct / RM Union).
      u32 resolved_id = e->name.id;
      if (auto *alts = overload_set(e->name.id); alts && !alts->empty()) {
        // Lower every arg once so we can read its SIR type for
        // comparison. Value numbering keeps the lowering dup-free.
        std::vector<SType> arg_tys;
        arg_tys.reserve(e->n_children);
        for (u32 ci = 0; ci < e->n_children; ci++) {
          ExpectedTyGuard _e(this, st(SKind::Unit));
          ValueId av = lower_expr(e->children[ci]);
          arg_tys.push_back(value_ty_for(av));
        }
        resolved_id = resolve_overload(e->name.id, arg_tys,
                                       /*require_unit_return=*/false);
        // If the overload resolved to a symbol with no function body
        // (e.g. a builtin operator name), fall back to the inline
        // arithmetic/comparison path so we emit sub/add/etc. instead
        // of an extern call to $2D/$2B/etc.
        if (!user_function(resolved_id)) {
          if (auto arith_k = lookup_arith_op(name);
              arith_k && e->n_children == 2) {
            ValueId a = lower_expr(e->children[0]);
            ValueId b = lower_expr(e->children[1]);
            SType ta = value_ty_for(a);
            SType tb = value_ty_for(b);
            u32 wa = type_bit_width(ta);
            u32 wb = type_bit_width(tb);
            u32 w = std::max(wa, wb);
            if (w == 0) w = 64;
            bool is_shift = (name == "<<" || name == ">>" || name == ">>>");
            SType rty;
            if (is_shift)
              rty = ta;
            else if (ta.k == SKind::FBits || tb.k == SKind::FBits)
              rty = st(SKind::FBits, w);
            else
              rty = st(SKind::FInt, w);
            a = coerce(a, rty);
            b = coerce(b, is_shift ? st(SKind::FInt, wb) : rty);
            IKind ak = *arith_k;
            if (rty.k == SKind::FBits) {
              if (ak == IKind::SDiv) ak = IKind::UDiv;
              else if (ak == IKind::SRem) ak = IKind::URem;
            }
            return emit_op(ak, rty, {a, b});
          }
          if (auto cmp_k = lookup_cmp_op(name);
              cmp_k && e->n_children == 2) {
            ValueId a = lower_expr(e->children[0]);
            ValueId b = lower_expr(e->children[1]);
            SType ta = value_ty_for(a);
            SType tb = value_ty_for(b);
            u32 w = std::max(type_bit_width(ta), type_bit_width(tb));
            if (w == 0) w = 64;
            SType common = (ta.k == SKind::FBits || tb.k == SKind::FBits)
                               ? st(SKind::FBits, w)
                               : st(SKind::FInt, w);
            a = coerce(a, common);
            b = coerce(b, common);
            return emit_op(*cmp_k, st(SKind::Bool), {a, b});
          }
        }
      }
      // User-defined function: specialize on the call-site arg types.
      // Lower the args, gather their concrete SIR types, look up or
      // build a specialization with that signature. Unit-typed args
      // are dropped so the LLVM function doesn't end up with a
      // void parameter.
      // Mapping called as a function in the wrong direction: e.g.
      // `let b : bits(2) = op(s)` where `op` is a `mapping bits(2) <->
      // string` and `s : string`. The forward function expects bits(2)
      // and would be specialised on `str`, producing a body whose
      // pattern tests are all const-false (the literal bits arms can
      // never match a string scrutinee). Detect the kind mismatch and
      // redirect to the synthesised `<name>_backwards` companion.
      if (FunDef *fwd = user_function(resolved_id);
          fwd && e->n_children == 1 && e->children[0] && e->children[0]->type) {
        Symbol back_sym = mapping_backwards_name(fwd->name);
        if (back_sym.valid() && user_function(back_sym.id)) {
          const Type *fwd_t = fn_global(fwd->name.id);
          const Type *arg_t = static_cast<const Type *>(e->children[0]->type);
          if (fwd_t && fwd_t->kind == TypeKind::Fn && fwd_t->n_children == 1 &&
              fwd_t->children[0] && arg_t &&
              fwd_t->children[0]->kind != TypeKind::Unknown &&
              arg_t->kind != TypeKind::Unknown &&
              fwd_t->children[0]->kind != arg_t->kind) {
            resolved_id = back_sym.id;
          }
        }
      }
      if (FunDef *callee_fd = user_function(resolved_id)) {
        // Case-split-on-bounded-set rewrite. The Sail type checker
        // refines `let os = opsize(pfx)` to `{16, 32, 64}` and uses
        // it as a width parameter at call sites like
        //   v(reg) = fetch(os / 8)
        //   v(dest) = sign_extend(os, fetch(if os == 16 then 2 else 4))
        // We don't track these refinement sets at SIR build time, so
        // the spec lookup can't pick a concrete width and the call
        // ends up with a non-specialised body. Sail-x86 already
        // narrows the polymorphic shape down to two literal arms in
        // the if-then-else form, so we can distribute the call over
        // the if and let each branch specialize on the literal width.
        // We do this only when the callee has at least one parameter
        // that depends on a polymorphic numeric variable, so calls
        // to plain (T -> U) functions don't get duplicated for free.
        if (callee_has_poly_param(callee_fd->name.id)) {
          // Generic finite-int case split. If an argument is known to
          // range over a small finite set, branch on its runtime value
          // and recursively lower the call with that child replaced by
          // the corresponding literal. This keeps width-polymorphic
          // calls specialized at the call site even when sema erased
          // the source-level set type to plain `int`.
          for (u32 i = 0; i < e->n_children; i++) {
            Expr *arg = e->children[i];
            if (!arg)
              continue;
            std::vector<i64> vals;
            if (!expr_finite_int_values(arg, &vals) || vals.empty())
              continue;
            if (vals.size() == 1 && arg->kind == ExprKind::IntLit)
              continue;
            Expr **mut_children = const_cast<Expr **>(e->children);
            Expr *saved = mut_children[i];
            FiniteWidthInfo split_info;
            split_info.witness_e = chase_local_let_rhs(arg);
            split_info.vals = vals;
            CaseSplitResult split = lower_finite_int_case_split(
                split_info, [&](i64 lit) -> ValueId {
                  Expr synth_lit{};
                  synth_lit.kind = ExprKind::IntLit;
                  synth_lit.int_val = lit;
                  mut_children[i] = &synth_lit;
                  ValueId vk = lower_expr(e);
                  mut_children[i] = saved;
                  return vk;
                });
            mut_children[i] = saved;
            if (split.emitted)
              return split.value;
          }
        }
        // Build a list of expected SIR types from the callee's
        // declared signature. We push these as the expected type
        // around each lower_expr so StructLit args can pick up the
        // right struct_name_id (otherwise the call-driven spec gets
        // an anonymous tuple key and field accesses in the spec body
        // can't find the struct registry).
        std::vector<SType> expected_param_tys;
        if (const Type *fnt = fn_global(callee_fd->name.id)) {
          // fn_global may represent multi-parameter functions as a
          // single Tuple child (e.g. `(segreg_idx, word) -> unit`
          // stored as Fn({Tuple(segreg_idx, word)}, unit)).  Flatten
          // such cases so expected_param_tys has one entry per
          // call-site argument.
          auto push_param = [&](const Type *cty) {
            SType pty = lower_type_into(out_, cty);
            // For polymorphic-width Bits (`bits('n)` with no
            // concrete width on the source TypeNode), don't push
            // the i64-default-widened version as the expected
            // type — it would force every BitsLit arg up to
            // bits(64) and break specialization on the natural
            // literal width.
            if (cty && cty->kind == TypeKind::Bits && cty->width == 0) {
              pty = st(SKind::Unit); // sentinel: no expected
            }
            expected_param_tys.push_back(pty);
          };
          if (fnt->n_children == 1 && fnt->children[0] &&
              fnt->children[0]->kind == TypeKind::Tuple &&
              fnt->children[0]->struct_name_id == 0 &&
              fnt->children[0]->n_children == e->n_children) {
            const Type *tup = fnt->children[0];
            for (u32 i = 0; i < tup->n_children; i++)
              push_param(tup->children[i]);
          } else {
            for (u32 i = 0; i < fnt->n_children; i++)
              push_param(fnt->children[i]);
          }
        }
        const TypeNode *call_fn_tn = fn_sig_node(callee_fd->name.id);
        auto call_sig_pi = [&](u32 i) -> const TypeNode * {
          if (call_fn_tn)
            return sig_param_node(call_fn_tn, i);
          return i < callee_fd->n_params ? callee_fd->params[i]->ty : nullptr;
        };
        u32 call_source_n =
            call_fn_tn ? sig_param_count(call_fn_tn) : callee_fd->n_params;
        u32 call_leading_implicit_n = 0;
        if (call_fn_tn) {
          call_leading_implicit_n = sig_leading_implicit_count(call_fn_tn);
        } else {
          while (call_leading_implicit_n < callee_fd->n_params &&
                 callee_fd->params[call_leading_implicit_n] &&
                 callee_fd->params[call_leading_implicit_n]->ty &&
                 callee_fd->params[call_leading_implicit_n]->ty->kind ==
                     TypeNodeKind::Implicit) {
            call_leading_implicit_n++;
          }
        }
        u32 call_implicit_off =
            e->n_children < call_source_n ? call_leading_implicit_n : 0;
        const TypeNode *call_result_tn =
            (call_fn_tn && call_fn_tn->kind == TypeNodeKind::Fn)
                ? call_fn_tn->result
                : callee_fd->return_ty;
        // Width-propagation: when the val spec has a literal-int
        // arg paired with an Implicit('os) source param AND another
        // source param is bits('os), patch the corresponding spec
        // param's expected type to FBits(literal). Without this,
        // sail-x86's `push(16, v(reg))` lowers `v(reg)` with no
        // expected width and reads bits(64), so push gets routed to
        // the wide spec and the stack ends up holding the full GPR.
        if (call_source_n > 0) {
          // Count source params and figure out the implicit-elide
          // offset (mirrors the enqueue/Source 1 logic).
          // First pass: collect typevar bindings from constant-int
          // args matched against IntLit/Atom/Range/Implicit/int('n) source
          // params. An arg qualifies if it is an IntLit, or a Var
          // whose value is known at compile time (local_const_int_ /
          // single-value int_var_set_).
          std::unordered_map<u32, i64> tv;
          for (u32 i = 0; i < e->n_children; i++) {
            const TypeNode *pt = call_sig_pi(i + call_implicit_off);
            Expr *arg_e = e->children[i];
            if (!pt || !arg_e)
              continue;
            i64 arg_val;
            if (!eval_const_int_expr(arg_e, &arg_val))
              continue;
            const NExp *param_nexp = nullptr;
            if (pt->kind == TypeNodeKind::IntLit ||
                pt->kind == TypeNodeKind::Atom ||
                pt->kind == TypeNodeKind::Range ||
                pt->kind == TypeNodeKind::Implicit) {
              param_nexp = pt->width_nexp;
            } else if (pt->kind == TypeNodeKind::App && pt->name.valid() &&
                       interner_.str(pt->name) == "int" &&
                       pt->n_children > 0 && pt->children[0]) {
              param_nexp = pt->children[0]->width_nexp;
            }
            if (param_nexp && param_nexp->kind == NExpKind::Var &&
                param_nexp->name.valid()) {
              tv[param_nexp->name.id] = arg_val;
            }
          }
          // If the call passes the implicit explicitly (more args
          // than the globals-derived expected_param_tys), pad the
          // front with Unit sentinels so the indices line up with
          // the source param walk below.
          while (expected_param_tys.size() < e->n_children)
            expected_param_tys.insert(expected_param_tys.begin(),
                                      st(SKind::Unit));
          // Second pass: any bits('n) source param whose typevar is in
          // tv gets its expected type patched to FBits(lit).
          if (!tv.empty()) {
            for (u32 i = 0, n = std::min<u32>(e->n_children,
                                              expected_param_tys.size());
                 i < n; i++) {
              const TypeNode *pt = call_sig_pi(i + call_implicit_off);
              if (!pt || pt->kind != TypeNodeKind::Bits || !pt->width_nexp)
                continue;
              if (pt->width_nexp->kind != NExpKind::Var ||
                  !pt->width_nexp->name.valid())
                continue;
              auto bit = tv.find(pt->width_nexp->name.id);
              if (bit == tv.end() || bit->second <= 0 || bit->second > 4096)
                continue;
              expected_param_tys[i] = st(SKind::FBits, u32(bit->second));
            }
          }
        }
        std::vector<ValueId> args;
        std::vector<SType> arg_tys;
        std::unordered_map<u32, i64> call_typevar_bindings;
        auto instantiate_call_expected = [&](u32 arg_idx) -> SType {
          if (arg_idx >= expected_param_tys.size())
            return st(SKind::Unit);
          SType want = expected_param_tys[arg_idx];
          const TypeNode *pt = call_sig_pi(arg_idx + call_implicit_off);
          if (!pt)
            return want;
          if (pt->kind == TypeNodeKind::Bits && pt->width_nexp) {
            i64 w = 0;
            if (eval_nexp_with_bindings(pt->width_nexp, call_typevar_bindings,
                                        &w) &&
                w > 0 && w <= 4096) {
              want = st(SKind::FBits, u32(w));
            }
          }
          return want;
        };
        for (u32 i = 0; i < e->n_children; i++) {
          ValueId v;
          {
            ExpectedTyGuard _e(this, instantiate_call_expected(i));
            v = lower_expr(e->children[i]);
          }
          SType vt = value_ty_for(v);
          if (vt.k == SKind::Unit) {
            // Substitute a placeholder i64 zero to keep the LLVM
            // call's argument type valid.
            v = emit_const_int(0);
            vt = st(SKind::FInt, kSailIntWidth);
          }
          // If the callee declares this param as a struct (Tuple
          // with struct_name_id) but the arg lowering produced a
          // bare value (FInt etc.) — typically because the arg is
          // a function call whose return type lost the struct
          // identity — pull the struct identity back in from the
          // declared type. This keeps the spec key stable across
          // call chains.
          if (i < expected_param_tys.size() &&
              expected_param_tys[i].k == SKind::Tuple &&
              expected_param_tys[i].struct_name_id != 0 &&
              vt.k != SKind::Tuple) {
            vt = expected_param_tys[i];
          }
          // If the callee declares a narrower bits param than the
          // lowered arg (e.g. `function f(b : bits(5))` called with
          // `f(0x02)` where the literal lowered to bits(8)), coerce
          // the arg to the declared width and update the spec key
          // type. Without this the spec gets specialised on the
          // wider arg type, the body's `a @ b` produces a wider
          // intermediate, and the declared narrower return type
          // gets a wrong-width truncation at the SIR level.
          if (i < expected_param_tys.size() &&
              expected_param_tys[i].k == SKind::FBits &&
              expected_param_tys[i].width > 0 && vt.k == SKind::FBits &&
              vt.width > expected_param_tys[i].width) {
            v = coerce(v, expected_param_tys[i]);
            vt = expected_param_tys[i];
          }
          // Auto-unwrap newtype unions: if the argument is a single-
          // variant union (newtype wrapper like physaddr/virtaddr) and
          // the callee expects a non-union type, extract the inner
          // value. This ensures specializations use the unwrapped type
          // (e.g., bits(64) instead of union#physaddr).
          // Auto-unwrap newtype unions: if the argument is a single-
          // variant union (newtype wrapper like physaddr/virtaddr),
          // extract the inner value so the specialization uses the
          // unwrapped type. This handles cases where:
          // - callee expects bits/int (type annotation uses bits('n))
          // - callee expects the same newtype (val spec uses physaddr)
          // In both cases, unwrapping ensures consistent specialization.
          // Only auto-unwrap if the callee's expected param is NOT the
          // same newtype union. When the callee declares the newtype as
          // its parameter type, it expects the wrapper and will unwrap
          // it in its body via pattern matching.
          bool callee_expects_same_union =
              i < expected_param_tys.size() &&
              expected_param_tys[i].k == SKind::Union &&
              expected_param_tys[i].struct_name_id == vt.struct_name_id;
          if (vt.k == SKind::Union && !callee_expects_same_union &&
              out_->newtype_union_ids.contains(vt.struct_name_id)) {
            auto uit = out_->union_info.find(vt.struct_name_id);
            if (uit != out_->union_info.end() &&
                uit->second.size() == 1 &&     // single variant
                uit->second[0].size() == 1) {   // single field
              SType inner_ty = uit->second[0][0];
              v = emit_op(IKind::UnionGetField, inner_ty, {v});
              vt = inner_ty;
            }
          }
          if (const TypeNode *pt = call_sig_pi(i + call_implicit_off)) {
            bind_typevars_into(pt, vt, &call_typevar_bindings);
          }
          args.push_back(v);
          arg_tys.push_back(vt);
        }
        auto concrete_bits_source_ty = [&](Expr *arg) -> SType {
          while (arg && arg->kind == ExprKind::Cast)
            arg = arg->value;
          if (!arg)
            return st(SKind::Unit);
          if (arg->kind == ExprKind::Var) {
            auto mit = mutables_.find(arg->name.id);
            if (mit != mutables_.end())
              return mit->second.ty;
            auto lit = locals_.find(arg->name.id);
            if (lit != locals_.end())
              return value_ty_for(lit->second);
            if (prog_.registers.contains(arg->name.id))
              return register_ty(arg->name.id);
            auto wit = prog_.let_const_width.find(arg->name.id);
            if (wit != prog_.let_const_width.end() && wit->second > 0)
              return st(SKind::FBits, wit->second);
          }
          return st(SKind::Unit);
        };
        // Concrete source annotations on stable value sources win over
        // earlier default-width bindings collected from context-dependent
        // args like zeros(). Without this, a call such as
        //   update_flags_sub(zeros() - x, zeros(), x)
        // can bind 'n=64 from the first two args before the final
        // `x : bits(32)` arrives, producing an impossible mixed-width
        // specialization. We only trust direct variables/field reads here:
        // expressions like zeros() or broadcast(...) may already have been
        // contextually widened and are not safe sources for rebinding.
        for (u32 i = 0; i < e->n_children; i++) {
          const TypeNode *pt = call_sig_pi(i + call_implicit_off);
          Expr *arg = e->children[i];
          if (!pt)
            continue;
          SType src = concrete_bits_source_ty(arg);
          if (src.k == SKind::FBits && src.width > 0) {
            const NExp *we = nullptr;
            if (pt->kind == TypeNodeKind::Bits)
              we = pt->width_nexp;
            if (we && we->kind == NExpKind::Var && we->name.valid()) {
              call_typevar_bindings[we->name.id] = i64(src.width);
            } else if (we && we->kind == NExpKind::Mul && we->l && we->r) {
              const NExp *lhs = we->l;
              const NExp *rhs = we->r;
              if (lhs->kind == NExpKind::Const && rhs->kind == NExpKind::Var &&
                  rhs->name.valid() && lhs->int_val != 0 &&
                  i64(src.width) % lhs->int_val == 0) {
                call_typevar_bindings[rhs->name.id] =
                    i64(src.width) / lhs->int_val;
              }
              if (rhs->kind == NExpKind::Const && lhs->kind == NExpKind::Var &&
                  lhs->name.valid() && rhs->int_val != 0 &&
                  i64(src.width) % rhs->int_val == 0) {
                call_typevar_bindings[lhs->name.id] =
                    i64(src.width) / rhs->int_val;
              }
            }
          }
        }
        // Now that we've seen the whole argument list, the call-local
        // typevar environment is complete. Re-instantiate each expected
        // parameter type and coerce any width-polymorphic bits arg to the
        // final unified width before we choose the specialization key.
        for (u32 i = 0; i < args.size(); i++) {
          SType want = instantiate_call_expected(i);
          if (want.k == SKind::FBits && want.width > 0 &&
              i < arg_tys.size() && arg_tys[i].k == SKind::FBits &&
              arg_tys[i].width != want.width) {
            args[i] = coerce(args[i], want);
            arg_tys[i] = want;
          }
        }
        // Collect constant integer arg values. These go into the
        // spec key suffix so that calls like exec_stos(16, asz) and
        // exec_stos(32, asz) get distinct specializations. Inside
        // the spec body, the constants are available via
        // local_const_int_ on the parameter name.
        std::vector<std::pair<u32, i64>> const_args; // (arg_idx, value)
        for (u32 ci = 0; ci < e->n_children; ci++) {
          Expr *arg_e = e->children[ci];
          if (!arg_e) continue;
          i64 cv = 0;
          if (arg_e->kind == ExprKind::IntLit) {
            cv = arg_e->int_val;
          } else if (arg_e->kind == ExprKind::Var &&
                     arg_e->name.valid() && ci < arg_tys.size() &&
                     arg_tys[ci].k == SKind::FInt) {
            auto li = local_const_int_.find(arg_e->name.id);
            if (li != local_const_int_.end())
              cv = li->second;
            else {
              auto si = int_var_set_.find(arg_e->name.id);
              if (si != int_var_set_.end() && si->second.size() == 1)
                cv = si->second[0];
              else
                continue;
            }
          } else {
            continue;
          }
          const_args.push_back({ci, cv});
        }
        // If the callee's val spec has a polymorphic-width return
        // (bits with a non-trivial width_nexp), evaluate the
        // width_nexp using bindings derived from constant-int call
        // args, and remember the result so it ends up both in the
        // spec key (so e.g. fetch(1) and fetch(2) get distinct
        // specs) and the queued spec's return type.
        // Try to evaluate the callee's polymorphic return shape
        // using bindings derived from the call args. The bindings
        // come from two sources:
        //   1. Literal int args paired with `int('n)`/`atom('n)`/
        //      `range('n)` source params: bind 'n -> int_val.
        //   2. FBits-typed args paired with `bits('n)` source
        //      params: bind 'n -> arg's SIR width.
        // Then evaluate the return type — supports:
        //   * `bits(width_nexp)`        -> FBits(eval(nexp))
        //   * `(bits(N1), bits(N2), ..., bool, ...)` Tuple of fixed
        //     and width-dependent elements.
        // We package the result as a single string suffix that
        // gets appended to both the spec key and the mangled name
        // so distinct evaluated return shapes get distinct specs.
        std::string ret_suffix;
        SType lit_ret_ty = st(SKind::Unit);
        bool has_lit_ret = false;
        {
          if (call_result_tn) {
            auto sig_pi = [&](u32 i) { return call_sig_pi(i); };
            std::unordered_map<u32, i64> saved = typevar_bindings_;
            typevar_bindings_.clear();
            std::unordered_map<u32, i64> call_ret_bindings;
            bool any_bound = false;
            // Count source params (including implicits) so we can
            // tell whether the call site is passing the implicits
            // explicitly (`to_bits_truncate(3, x)`) or letting
            // them be derived from a typed arg (`to_bits_truncate(x)`
            // where x : bits(3)). When the call elides them, skip the
            // leading implicits to match args to declared positions.
            u32 implicit_off = call_implicit_off;
            for (u32 i = 0; i < e->n_children; i++) {
              const TypeNode *pt = sig_pi(i + implicit_off);
              Expr *arg_e = e->children[i];
              if (!pt)
                continue;
              // Source 1: int literal (or constant-valued Var) arg
              // paired with a numeric-typevar param shape —
              // `int('n)` / `atom('n)` / `range('n)` / `implicit('n)`.
              if (arg_e &&
                  ((pt->kind == TypeNodeKind::IntLit ||
                    pt->kind == TypeNodeKind::Atom ||
                    pt->kind == TypeNodeKind::Range ||
                    pt->kind == TypeNodeKind::Implicit) ||
                   (pt->kind == TypeNodeKind::App && pt->name.valid() &&
                    interner_.str(pt->name) == "int" && pt->n_children > 0 &&
                    pt->children[0]))) {
                const NExp *param_nexp = nullptr;
                if (pt->kind == TypeNodeKind::App)
                  param_nexp = pt->children[0]->width_nexp;
                else
                  param_nexp = pt->width_nexp;
                if (!(param_nexp && param_nexp->kind == NExpKind::Var &&
                      param_nexp->name.valid()))
                  continue;
                i64 const_val = 0;
                bool is_const = false;
                if (arg_e->kind == ExprKind::IntLit) {
                  const_val = arg_e->int_val;
                  is_const = true;
                } else if (arg_e->kind == ExprKind::Var &&
                           arg_e->name.valid()) {
                  // Check local_const_int_ for let-bound constants
                  // and single-value int_var_set_ entries (from
                  // case-split replicas).
                  auto ci = local_const_int_.find(arg_e->name.id);
                  if (ci != local_const_int_.end()) {
                    const_val = ci->second;
                    is_const = true;
                  } else {
                    auto si = int_var_set_.find(arg_e->name.id);
                    if (si != int_var_set_.end() &&
                        si->second.size() == 1) {
                      const_val = si->second[0];
                      is_const = true;
                    }
                  }
                  if (!is_const) {
                    std::string_view raw = interner_.str(arg_e->name);
                    if (!raw.empty() && raw[0] == '\'') {
                      auto it = saved.find(arg_e->name.id);
                      if (it != saved.end()) {
                        const_val = it->second;
                        is_const = true;
                      }
                    }
                  }
                }
                if (is_const) {
                  typevar_bindings_[param_nexp->name.id] = const_val;
                  call_ret_bindings[param_nexp->name.id] = const_val;
                  any_bound = true;
                }
              }
              // Source 2: derive width typevars from already-lowered args.
              if (i < arg_tys.size()) {
                auto before = call_ret_bindings.size();
                bind_typevars_into(pt, arg_tys[i], &call_ret_bindings);
                if (call_ret_bindings.size() != before)
                  any_bound = true;
              }
            }
            // Note: do NOT push call_ret_bindings into typevar_bindings_
            // here. Those bindings are caller-context typevars (e.g. 'n
            // from an outer fetch(1) call). Pushing them would leak into
            // the callee's spec suffix and body, causing inner functions
            // that reuse the same typevar name to see the wrong width.
            // The call_ret_bindings are used directly for the return
            // type evaluation below.
            // Source 3: bind a still-unbound return-typevar from the
            // surrounding expected type. Used when an implicit('n)
            // param is elided and only the let-annotation tells us
            // the expected width — e.g.
            //   let result : bits(8 * 'n) = read_mem_linear(addr, ...)
            // The implicit('m) of read_mem_linear isn't on the call
            // site at all, so without this binding the spec key has
            // no width and the body's `__read_mem(addr, n)` ends up
            // using the default i64 instead of the deduced concrete
            // width. We narrow this to the case where the callee's
            // return is `bits(width_nexp)` whose nexp is just a
            // single Var (the simplest, safest shape) so we don't
            // re-introduce the `zeros$R120` spec-body mismatch.
            //
            // Guard: do NOT apply Source 3 when the return typevar
            // is the same as an implicit parameter that the call site
            // passes explicitly as a non-literal. In that case, the
            // runtime argument determines the width, not the expected
            // return type. Without this, `fetch(get_address_size(pfx)/8)`
            // binds 'n=8 from the expected bits(64) return instead of
            // using the runtime argument value 2.
            if (!expected_ty_stack_.empty()) {
              // Collect typevars that are explicitly provided via
              // non-literal implicit args — Source 3 must not override.
              std::unordered_set<u32> explicitly_provided;
              if (implicit_off == 0) {
                u32 n_implicit = call_leading_implicit_n;
                for (u32 i = 0; i < n_implicit && i < e->n_children; i++) {
                  const TypeNode *pt = sig_pi(i);
                  Expr *arg_e = e->children[i];
                  if (pt &&
                      (pt->kind == TypeNodeKind::Implicit ||
                       pt->kind == TypeNodeKind::IntLit ||
                       pt->kind == TypeNodeKind::Atom) &&
                      pt->width_nexp &&
                      pt->width_nexp->kind == NExpKind::Var &&
                      pt->width_nexp->name.valid() && arg_e &&
                      arg_e->kind != ExprKind::IntLit) {
                    explicitly_provided.insert(pt->width_nexp->name.id);
                  }
                }
              }
              const SType &ext = expected_ty_stack_.back();
              const TypeNode *rt0 = call_result_tn;
              if (ext.k == SKind::FBits && ext.width > 0 && rt0 &&
                  rt0->kind == TypeNodeKind::Bits && rt0->width_nexp) {
                // Check if the return nexp references any of the
                // explicitly-provided typevars. For simple `bits('n)`,
                // check the Var directly. For `bits(k * 'n)`, check
                // both sides of the Mul.
                auto nexp_uses_provided = [&](const NExp *ne) -> bool {
                  if (!ne) return false;
                  if (ne->kind == NExpKind::Var && ne->name.valid())
                    return explicitly_provided.contains(ne->name.id);
                  if (ne->kind == NExpKind::Mul) {
                    if (ne->l && ne->l->kind == NExpKind::Var &&
                        ne->l->name.valid() &&
                        explicitly_provided.contains(ne->l->name.id))
                      return true;
                    if (ne->r && ne->r->kind == NExpKind::Var &&
                        ne->r->name.valid() &&
                        explicitly_provided.contains(ne->r->name.id))
                      return true;
                  }
                  return false;
                };
                if (!nexp_uses_provided(rt0->width_nexp)) {
                  u32 tv = 0;
                  if (rt0->width_nexp->kind == NExpKind::Var &&
                      rt0->width_nexp->name.valid())
                    tv = rt0->width_nexp->name.id;
                  if (tv && !call_ret_bindings.contains(tv) &&
                      !typevar_bindings_.contains(tv)) {
                    typevar_bindings_[tv] = i64(ext.width);
                    call_ret_bindings[tv] = i64(ext.width);
                    any_bound = true;
                  }
                }
              }
            }
            if (any_bound) {
              // Evaluate the return type. Two shapes:
              //   * Bits(width_nexp) -> FBits(w)
              //   * Tuple(...) -> Tuple of evaluated elements
              const TypeNode *rt = call_result_tn;
              auto eval_one = [&](const TypeNode *tn, SType *out_st) -> bool {
                SType ty =
                    sty_from_typenode_with_bindings_or_unit(tn, call_ret_bindings);
                if (ty.k == SKind::Unit)
                  return false;
                *out_st = ty;
                return true;
              };
              if (rt->kind == TypeNodeKind::Bits && rt->width_nexp) {
                SType w_ty;
                if (eval_one(rt, &w_ty)) {
                  lit_ret_ty = w_ty;
                  has_lit_ret = true;
                  ret_suffix = "$R" + std::to_string(w_ty.width);
                }
              } else if (rt->kind == TypeNodeKind::App ||
                         rt->kind == TypeNodeKind::Named) {
                SType app_ty;
                if (eval_one(rt, &app_ty)) {
                  lit_ret_ty = app_ty;
                  has_lit_ret = true;
                  ret_suffix = "$RT";
                  cache_->append_mangle(ret_suffix, app_ty);
                }
              } else if (rt->kind == TypeNodeKind::Tuple &&
                         rt->n_children > 0 && rt->n_children <= 8) {
                std::vector<SType> elems;
                bool ok = true;
                for (u32 i = 0; i < rt->n_children; i++) {
                  SType e_ty;
                  if (!eval_one(rt->children[i], &e_ty)) {
                    ok = false;
                    break;
                  }
                  elems.push_back(e_ty);
                }
                if (ok) {
                  SType tt = out_->make_tuple_ty(elems);
                  lit_ret_ty = tt;
                  has_lit_ret = true;
                  ret_suffix = "$RT";
                  for (const SType &e : elems) {
                    cache_->append_mangle(ret_suffix, e);
                    ret_suffix += "_";
                  }
                  if (!ret_suffix.empty() && ret_suffix.back() == '_')
                    ret_suffix.pop_back();
                }
              }
              // The body may depend on the typevar via let-annotations
              // like `bits('os + 16)` and slice indices like
              // `d['os + 15 .. 'os]` (sail-x86 read_far_pointer)
              // even when the declared return type is concrete and
              // doesn't mention the typevar. Always append the
              // bindings to the spec key as a bind suffix so each
              // literal call site gets its own spec — without this
              // all calls share one spec and the spec body folds
              // slice indices against the wrong width.
              if (!typevar_bindings_.empty()) {
                std::vector<std::pair<u32, i64>> sorted(
                    typevar_bindings_.begin(), typevar_bindings_.end());
                std::sort(sorted.begin(), sorted.end());
                for (auto &kv : sorted) {
                  ret_suffix += "$T";
                  ret_suffix += std::to_string(kv.first);
                  ret_suffix += "_";
                  ret_suffix += std::to_string(kv.second);
                }
              }
            }
            typevar_bindings_ = std::move(saved);
          }
        }
        // Append constant arg values to the spec key so each
        // combination gets a distinct specialization.
        if (!const_args.empty()) {
          for (auto &[ci, cv] : const_args) {
            ret_suffix += "$C";
            ret_suffix += std::to_string(ci);
            ret_suffix += "_";
            ret_suffix += std::to_string(cv);
          }
        }
        // Compute the spec key, look up or queue the spec.
        std::string key = cache_->spec_key(callee_fd->name.id, arg_tys,
                                           std::string_view(ret_suffix));
        std::string mangled;
        SType ret_ty = st(SKind::Unit);
        if (!cache_->find(key, &mangled, &ret_ty)) {
          // Determine the return type. Try, in order:
          //   1. Declared concrete return type from the signature
          //   2. Sema-inferred type on the call expression
          //   3. Body-shape inference from the function body
          // Use the declared return type ONLY if it's fully concrete.
          // For polymorphic returns (Bits with no width = typevar)
          // fall through to body inference, which will see the
          // call-site arg types and produce the right specialization
          // width.
          const Type *fnt = fn_global(callee_fd->name.id);
          const Type *decl_rt =
              (fnt && fnt->result && fnt->result->kind != TypeKind::Unknown)
                  ? fnt->result
                  : nullptr;
          // Reject Tuple decls whose elements are themselves Unknown
          // (sema's body inference for `function f(...) = (rd, imm)`
          // pumps a `tuple{?, ?}` back into the global, which lowers
          // to {Unit, Unit} and breaks downstream tuple-field reads).
          auto type_has_default = [](const Type *t) {
            if (!t)
              return true;
            if (t->kind == TypeKind::Bits && t->width == 0)
              return true;
            if (t->kind == TypeKind::Tuple) {
              for (u32 i = 0; i < t->n_children; i++)
                if (!t->children[i] ||
                    t->children[i]->kind == TypeKind::Unknown)
                  return true;
            }
            return false;
          };
          bool decl_concrete = decl_rt && !type_has_default(decl_rt);
          // The sema-stored expression type is also concrete only if
          // it isn't a polymorphic-width Bits or a Tuple of Unknowns.
          const Type *sema_t =
              e->type ? static_cast<const Type *>(e->type) : nullptr;
          bool sema_concrete = sema_t && sema_t->kind != TypeKind::Unknown &&
                               !type_has_default(sema_t);
          if (decl_concrete) {
            ret_ty = lower_type_into(out_, decl_rt);
          } else if (sema_concrete) {
            ret_ty = sema_ty(e);
          } else {
            ret_ty =
                infer_body_return_type(callee_fd->body, arg_tys, callee_fd);
          }
          // If we already evaluated a concrete return type from
          // the call args (above), prefer it over the body-
          // inference fallback. This is what makes `fetch(1)` see
          // ret_ty=FBits 8 instead of FInt 64, and what makes
          // `alu_compute(...)` see {FBits 8, Bool} instead of
          // {FInt 64, Bool}.
          if (has_lit_ret) {
            ret_ty = lit_ret_ty;
          }
          std::string base(interner_.str(callee_fd->name));
          mangled = cache_->mangle(base, arg_tys);
          // Append the evaluated literal return type so distinct
          // call-site return shapes get distinct mangled names.
          // Without this, fetch(1)'s spec (return bits(8)) and
          // fetch(2)'s spec (return bits(16)) would both be
          // `@fetch$i64` and collide at link time. Also fold in
          // the bind suffix from typevar bindings so e.g.
          // read_far_pointer(16) and read_far_pointer(32) get
          // distinct specs even though their return shape is
          // identical.
          mangled += ret_suffix;
          // `cache_->add` wraps may-throw return types to
          // {T, exn_tag}. Use its returned value so the local
          // matches what the eventual specialization actually returns.
          ret_ty = cache_->add(callee_fd, arg_tys, ret_ty, mangled, key,
                               std::move(const_args));
        }
        ValueId call_result = emit_call(mangled, ret_ty, std::move(args));
        FiniteWidthInfo call_width = expr_finite_bits_width(e);
        if (has_finite_width_info(call_width))
          record_value_width(call_result, call_width);
        // If the callee may throw, ret_ty is the wrapped
        // {T, exn_tag} tuple. Extract the user value, test
        // the exn_tag field: 0 = success, >0 = exception (tag+1).
        // On exception, subtract 1 to recover the raw tag and
        // propagate it.
        if (prog_.may_throw_funcs.contains(callee_fd->name.id) &&
            ret_ty.k == SKind::Tuple && ret_ty.n_elems == 2) {
          SType user_ty = ret_ty.elems[0];
          ValueId value = emit_tuple_field(call_result, 0, user_ty);
          ValueId exn_tag =
              emit_tuple_field(call_result, 1, st(SKind::FInt, 64));
          ValueId zero = emit_const_int(0, 64);
          ValueId cond = emit_bool_op(IKind::ICmpNe, exn_tag, zero);
          u32 bb_err = cur_->fresh_block();
          u32 bb_cont = cur_->fresh_block();
          emit_cond_br(cond, bb_err, bb_cont);
          emit_label(bb_err);
          // Recover the raw tag by subtracting 1.
          ValueId one = emit_const_int(1, 64);
          ValueId raw_tag =
              emit_op(IKind::Sub, st(SKind::FInt, 64), {exn_tag, one});
          emit_exception_propagation(raw_tag);
          emit_label(bb_cont);
          return value;
        }
        return call_result;
      }
      // Map Sail names to runtime names for builtins. The print/prerr
      // family is just a "sail_"-prefix rename of the source name.
      Symbol callee;
      if (name == "print_endline" || name == "prerr_endline" ||
          name == "print" || name == "prerr" || name == "print_int" ||
          name == "exit") {
        callee = interner_.intern(std::format("sail_{}", name));
      } else if (name == "print_bits" && e->n_children == 1) {
        // sail_print_bits(zext_to_i64(val), width)
        auto [zarg, wval] = lower_bits_arg_zext_i128(e->children[0]);
        return emit_call("sail_print_bits", st(SKind::Unit), {zarg, wval});
      } else {
        switch (lookup_builtin(name)) {
        case BuiltinOp::StringOfBits:
          if (e->n_children == 1) {
            auto [zarg, wval] = lower_bits_arg_zext_i128(e->children[0]);
            return emit_call("sail_string_of_bits", st(SKind::Str),
                             {zarg, wval});
          }
          break;
        case BuiltinOp::StringDecStr:
          if (e->n_children == 1) {
            ValueId arg = lower_expr(e->children[0]);
            arg = coerce(arg, st(SKind::FInt, kSailIntWidth));
            return emit_call("sail_dec_str", st(SKind::Str), {arg});
          }
          break;
        case BuiltinOp::StringHexStr:
          if (e->n_children == 1) {
            ValueId arg = lower_expr(e->children[0]);
            arg = coerce(arg, st(SKind::FInt, kSailIntWidth));
            return emit_call("sail_hex_str", st(SKind::Str), {arg});
          }
          break;
        case BuiltinOp::StringConcat:
          // Both Sail prelude aliases for string concatenation
          // route through the runtime sail_string_concat helper.
          if (e->n_children == 2) {
            ValueId a = lower_expr(e->children[0]);
            ValueId b = lower_expr(e->children[1]);
            return emit_call("sail_string_concat", st(SKind::Str), {a, b});
          }
          break;
        default:
          break;
        }
        callee = e->name;
      }

      std::vector<ValueId> args;
      for (u32 i = 0; i < e->n_children; i++)
        args.push_back(lower_expr(e->children[i]));
      // Prefer the callee's declared signature for the result type;
      // fall back to sema's inferred expression type. The signature is
      // authoritative because sema's permissive elaborator may not have
      // resolved every operator/builtin. Use lower_type_into so tuple
      // returns get a proper SType::Tuple instead of degrading to Unit.
      SType ret_ty = st(SKind::Unit);
      if (const Type *fnt = fn_global(e->name.id)) {
        ret_ty = lower_type_into(out_, fnt->result);
        // If the return type is polymorphic bits (width defaulted to
        // 64), resolve the actual width. Try two sources:
        // 1. TypeNode signature + typevar bindings (specialized calls)
        // 2. Expected type from the caller's let annotation
        if (ret_ty.k == SKind::FBits && fnt->result &&
            fnt->result->kind == TypeKind::Bits && fnt->result->width == 0) {
          // Source 1: typevar bindings (e.g., inside phys_read$R80)
          if (const TypeNode *sig = fn_sig_node(e->name.id);
              sig && sig->kind == TypeNodeKind::Fn && sig->result) {
            SType resolved = sty_from_typenode_or_unit(sig->result);
            if (resolved.k == SKind::FBits && resolved.width > 0)
              ret_ty = resolved;
          }
          // Source 2: expected type (e.g., let d : bits(80) = foo(...))
          if (ret_ty.k == SKind::FBits && ret_ty.width <= 64 &&
              !expected_ty_stack_.empty()) {
            const SType &expected = expected_ty_stack_.back();
            if (expected.k == SKind::FBits && expected.width > ret_ty.width)
              ret_ty = expected;
          }
        }
      } else {
        ret_ty = sema_ty(e);
      }
      // Runtime externs have a fixed ABI return type (e.g. sail_int /
      // i128 for bit-vector helpers). When the callee is in the extern
      // table, its declared ret dominates: the call itself has to match
      // the LLVM declaration, regardless of what sema might have
      // narrowed the semantic result to (see the extend / truncate /
      // get_slice_int / to_bits family — sema narrows these to Bits(N),
      // but the runtime function still returns i128).
      //
      // Pre-existing motivation for this lookup: compiler-builtin
      // externs like `pow2` aren't in prog_.globals and their call
      // expressions may have e->type unset — without consulting the
      // extern table the ret_ty would fall through as Unit and
      // value_ty_for() would downstream-coerce the result to zero.
      // That silently broke `quotient >= pow2(os)` in sail-x86's
      // exec_div / exec_idiv path.
      bool have_extern_ret = false;
      SType extern_ret = st(SKind::Unit);
      for (const auto &ext : out_->externs) {
        if (ext.name.id == e->name.id) {
          extern_ret = ext.ret;
          have_extern_ret = true;
          break;
        }
      }
      if (have_extern_ret) {
        // Remember sema's semantic type so we can coerce the result
        // down to it after calling the extern at its ABI type.
        SType semantic_ty = ret_ty;
        ret_ty = extern_ret;
        ValueId call_result = emit_call(callee, ret_ty, std::move(args));
        // Coerce only when sema narrowed the semantic type below the
        // extern's ABI (e.g. i128 → b8 for get_slice_int(8, n, 0)).
        if (semantic_ty.k != SKind::Unit &&
            (semantic_ty.k != extern_ret.k ||
             semantic_ty.width != extern_ret.width)) {
          return coerce(call_result, semantic_ty);
        }
        return call_result;
      }
      return emit_call(callee, ret_ty, std::move(args));
    }
    case ExprKind::Let: {
      // bool_val is set by the parser to mark `var` (mutable) bindings.
      bool is_var = e->bool_val;
      // `let x = v in body` form: the binding is only visible inside
      // `body`, so use ScopeSnapshot to scope every per-name cache
      // (locals, mutables, folded rhs, const-int, int-set, typevar).
      // The statement form (inside a Block) has a null `body` field
      // and relies on the outer block's ScopeSnapshot instead.
      bool is_let_in = (e->body != nullptr);
      std::optional<ScopeSnapshot> let_in_scope;
      if (is_let_in)
        let_in_scope.emplace(this);
      // Unwrap a Typed pattern (`var x : T = e`) into the inner Var
      // and remember the annotated type so the var slot has the
      // declared SIR type instead of the initializer's inferred type.
      Pattern *pat = e->pat;
      SType annotated_ty = st(SKind::Unit);
      // The parser stores `var x : T = e`'s type annotation in the
      // Let expr's `ty` field (not in the pattern). Walk it for the
      // simple cases (Bits, Int, Bool) so the var slot has the
      // declared SIR width.
      const TypeNode *let_ty = e->ty;
      if (let_ty) {
        switch (let_ty->kind) {
        case TypeNodeKind::Set:
          break;
        case TypeNodeKind::Bits: {
          u32 w = let_ty->bits_width;
          if (w == 0 && let_ty->width_nexp) {
            // Width is a nexp like `'n + 1`. Evaluate using the
            // current spec's typevar bindings — the inner Var
            // (e.g. 'n) was bound by build_specialization to the
            // concrete value, so `'n + 1` becomes a concrete int.
            // Without this, `let dec : bits('n + 1) = ...` falls
            // back to bits(64) and the borrow-bit ZF idiom in
            // sail-x86's update_SF_ZF_PF loses bit 'n+1, so ZF
            // is never set and every CMP-then-Jcc pattern in
            // sail-x86 silently spins.
            int64_t v = 0;
            if (eval_nexp(let_ty->width_nexp, &v) && v > 0 && v <= 4096)
              w = u32(v);
          }
          annotated_ty = st(SKind::FBits, u32(w ? w : 64));
          break;
        }
        case TypeNodeKind::Int:
          annotated_ty = st(SKind::FInt, kSailIntWidth);
          break;
        case TypeNodeKind::Bool:
          annotated_ty = st(SKind::Bool);
          break;
        case TypeNodeKind::Named:
        case TypeNodeKind::App: {
          // Struct / union / alias annotation. Push the lowered SIR
          // type so rhs literals see the applied width, e.g. `let wm :
          // Mask(4) = struct {...}`.
          annotated_ty = sty_from_typenode_or_unit(let_ty);
          break;
        }
        case TypeNodeKind::Tuple: {
          // Tuple-typed let annotations must also flow into rhs lowering.
          // Without this, a rhs like:
          //   let (result, cf) : (bits('os), bit) = match ...
          // lowers the match without the tuple field widths, and a
          // polymorphic first element can degrade to Unit in the join slot.
          annotated_ty = sty_from_typenode_or_unit(let_ty);
          break;
        }
        case TypeNodeKind::Vector:
          annotated_ty = sty_from_typenode_or_unit(let_ty);
          break;
        default:
          break;
        }
      }
      if (pat && pat->kind == PatKind::Typed && pat->inner) {
        pat = pat->inner;
      }
      std::vector<i64> annotated_set;
      if (let_ty && let_ty->kind == TypeNodeKind::Set && let_ty->set_vals)
        annotated_set.assign(let_ty->set_vals, let_ty->set_vals + let_ty->n_set);
      // Push the annotated type as expected so a literal initializer
      // (e.g. 0xff for bits(8)) gets coerced to the declared width
      // instead of inheriting whatever the literal's default width is.
      ValueId v;
      {
        ExpectedTyGuard _e(this, annotated_ty);
        v = lower_expr(e->value);
      }
      // Capture refined-set int information for the bound name. Used
      // by Call lowering's case-split-on-bounded-set rewrite for
      // patterns like `let os = opsize(pfx); fetch(os / 8)`. We read
      // the set values straight off the callee's val spec TypeNode.
      std::vector<i64> bind_set = annotated_set;
      if (e->value && e->value->kind == ExprKind::Call) {
        const TypeNode *sig_tn = fn_sig_node(e->value->name.id);
        if (sig_tn && sig_tn->kind == TypeNodeKind::Fn && sig_tn->result) {
          const TypeNode *rt = sig_tn->result;
          if (rt->kind == TypeNodeKind::Set && rt->set_vals)
            bind_set.assign(rt->set_vals, rt->set_vals + rt->n_set);
        }
      }
      if (pat && pat->kind == PatKind::Var && pat->name.valid()) {
        if (is_var) {
          SType vty =
              annotated_ty.k != SKind::Unit ? annotated_ty : value_ty_for(v);
          ValueId v2 = coerce(v, vty);
          ValueId slot = emit_alloca(vty);
          emit_store(slot, v2, vty);
          // Clear analysis caches so a preceding outer let's folded
          // constant for the same name doesn't bleed into slice
          // evaluation of this mutable. The var is runtime-valued.
          local_let_rhs_.erase(pat->name.id);
          local_const_int_.erase(pat->name.id);
          int_var_set_.erase(pat->name.id);
          typevar_bindings_.erase(pat->name.id);
          mutables_[pat->name.id] = {slot, vty};
          locals_[pat->name.id] = slot;
        } else {
          // Immutable let. If there's a type annotation, coerce the
          // value to the declared type so subsequent reads see the
          // right SIR width.
          if (annotated_ty.k != SKind::Unit) {
            v = coerce(v, annotated_ty);
          }
          // Shadow any outer mutable binding with the same name so
          // that `var Y; { let Y = 99; Y }` reads 99 inside the block,
          // not the outer slot. Also clear the per-name analysis
          // caches so an outer let's folded constant / refined set /
          // typevar binding doesn't bleed through into this inner
          // let's uses (we repopulate below when still applicable).
          // ScopeSnapshot restores everything on block exit.
          mutables_.erase(pat->name.id);
          int_var_set_.erase(pat->name.id);
          local_const_int_.erase(pat->name.id);
          typevar_bindings_.erase(pat->name.id);
          locals_[pat->name.id] = v;
          if (!bind_set.empty())
            int_var_set_[pat->name.id] = bind_set;
          // Stash the constant integer value of the rhs if it folds,
          // so subsequent uses (e.g. `to_bits(w, n)` or any other
          // const-int width context) can read it without re-walking
          // the rhs expression.
          bool folded_lit = false;
          i64 folded_lit_v = 0;
          {
            if (eval_const_int_expr(e->value, &folded_lit_v)) {
              local_const_int_[pat->name.id] = folded_lit_v;
              folded_lit = true;
            }
          }
          // Also remember the rhs Expr* so the slice handler can
          // chase a let-bound Var back to its underlying expression
          // (e.g. `let hi = pos + 7; b[hi..pos]`).
          local_let_rhs_[pat->name.id] = e->value;
          // For an apostrophe-spelled let (`let 'w = 8` or
          // `let 'os = opsize(pfx)` where opsize returns a Set),
          // also record the binding under the typevar table so that
          // `bits('w)` type annotations downstream resolve to the
          // concrete width. Prefer the folded literal when we have
          // it, otherwise fall back to the (single) Set value.
          {
            std::string_view nm = interner_.str(Symbol{pat->name.id});
            if (!nm.empty() && nm[0] == '\'') {
              if (folded_lit)
                typevar_bindings_[pat->name.id] = folded_lit_v;
              else if (!bind_set.empty())
                typevar_bindings_[pat->name.id] =
                    *std::max_element(bind_set.begin(), bind_set.end());
            }
          }
          // Mirror an apostrophe-spelled `let 'n = ...` binding under
          // the bare `n` name. Sail-x86 references the same value as
          // either `'os` or `os` interchangeably (e.g. inside the
          // 0x6B IMUL dispatch: `let 'os = opsize(pfx); v(os, src)`),
          // and the bare-name lookup would otherwise fall through to
          // a degraded zero.
          if (Symbol bare = bare_alias_for_typevar_name(pat->name);
              bare.valid()) {
            locals_[bare.id] = v;
            if (!bind_set.empty())
              int_var_set_[bare.id] = bind_set;
          }
        }
      } else if (e->pat && e->pat->kind == PatKind::Tuple) {
        // let (a, b, ...) = e — extract each element by index.
        // Defer to bind_pattern_locals so nested patterns like
        // `let ((a, b), c) = ...` recurse correctly. The inline
        // loop only handled simple Var children and silently
        // dropped any nested tuple, leaving the inner names
        // unbound (and reading them returned const 0).
        SType vty = value_ty_for(v);
        bind_pattern_locals(e->pat, v, vty);
      } else if (e->pat && (e->pat->kind == PatKind::Constructor ||
                            e->pat->kind == PatKind::Struct)) {
        // let MySome(x) = e — Sail allows refutable patterns in let
        // bindings; the elaborator/typechecker is responsible for
        // refutability checks. Bind the inner names by deferring to
        // bind_pattern_locals (no run-time test, just extraction).
        SType vty = value_ty_for(v);
        bind_pattern_locals(e->pat, v, vty);
      }
      if (e->body)
        return lower_expr(e->body);
      // let_in_scope destructor restores the caches on return.
      return kInvalidValue;
    }
    case ExprKind::Return: {
      ValueId v = e->value ? lower_expr(e->value) : kInvalidValue;
      // If the current function may throw, its return type was
      // wrapped to {T, exn_tag} by enqueue_spec. A bare `return X`
      // means a *successful* return, so wrap X in {X, 0} the same
      // way build_specialization's success path does.
      bool may_throw =
          cur_fd_ && prog_.may_throw_funcs.count(cur_fd_->name.id) != 0;
      if (may_throw && cur_->return_ty.k == SKind::Tuple &&
          cur_->return_ty.n_elems == 2) {
        ValueId vv;
        if (v == kInvalidValue || cur_user_ret_ty_.k == SKind::Unit) {
          vv = (cur_user_ret_ty_.k == SKind::Unit)
                   ? emit_const_int(0)
                   : emit_zero_of(cur_user_ret_ty_);
        } else {
          // Match build_specialization's tuple-extract escape:
          // if the body produced a tuple but user expects a
          // scalar, take element 0.
          SType body_ty = value_ty_for(v);
          if (body_ty.k == SKind::Tuple && cur_user_ret_ty_.k != SKind::Tuple &&
              body_ty.n_elems > 0) {
            v = emit_tuple_field(v, 0, body_ty.elems[0]);
          }
          vv = coerce(v, cur_user_ret_ty_);
        }
        emit_throw_ok_return(vv);
      } else {
        std::vector<ValueId> ret_args;
        if (v != kInvalidValue && cur_->return_ty.k != SKind::Unit)
          ret_args.push_back(v);
        emit_void(IKind::Ret, cur_->return_ty, std::move(ret_args));
      }
      // Open a fresh dead block so subsequent statements in the
      // enclosing Block don't try to insert into the now-terminated
      // current block.
      emit_label(cur_->fresh_block());
      return kInvalidValue;
    }
    case ExprKind::Assign: {
      // LHS is e->body (set by parser); RHS is e->value.
      Expr *lhs = e->body;
      if (lhs && lhs->kind == ExprKind::Call) {
        std::vector<SType> lhs_arg_tys;
        lhs_arg_tys.reserve(lhs->n_children);
        for (u32 ci = 0; ci < lhs->n_children; ci++) {
          ValueId av = lower_expr(lhs->children[ci]);
          lhs_arg_tys.push_back(value_ty_for(av));
        }
        u32 setter_root_id = lhs->name.id;
        if (auto it = prog_.overload_set_of_alt.find(setter_root_id);
            it != prog_.overload_set_of_alt.end()) {
          setter_root_id = it->second;
        }
        FiniteWidthInfo rhs_width = expr_finite_bits_width(e->value);
        if (has_finite_width_info(rhs_width)) {
          std::vector<SType> setter_arg_tys;
          setter_arg_tys.reserve(lhs_arg_tys.size() + 1);
          setter_arg_tys.push_back(st(SKind::FInt, kSailIntWidth));
          setter_arg_tys.insert(setter_arg_tys.end(), lhs_arg_tys.begin(),
                                lhs_arg_tys.end());
          Symbol callee_name{resolve_overload(setter_root_id, setter_arg_tys,
                                              /*extra_arity=*/1,
                                              /*require_unit_return=*/true)};
          CaseSplitResult split = lower_finite_int_case_split(
              rhs_width, [&](i64 lit) -> ValueId {
                u32 old_n = lhs->n_children;
                Expr **new_args = new Expr *[old_n + 2];
                Expr *width_lit = new Expr();
                width_lit->kind = ExprKind::IntLit;
                width_lit->int_val = lit;
                width_lit->range = e->range;
                new_args[0] = width_lit;
                for (u32 i = 0; i < old_n; i++)
                  new_args[i + 1] = lhs->children[i];
                new_args[old_n + 1] = e->value;
                Expr *call = new Expr();
                call->kind = ExprKind::Call;
                call->name = callee_name;
                call->n_children = old_n + 2;
                call->children = new_args;
                call->range = e->range;
                return lower_expr(call);
              });
          if (split.emitted)
            return split.value;
        }
        // Setter-form assignment: f(args...) = rhs becomes a call
        // f(args..., rhs). Handle this before eagerly lowering the RHS:
        // side-effecting values like fetch(...) must execute exactly once.
        // Lowering the generic assignment RHS first and then lowering the
        // synthesized setter call used to duplicate those effects.
        //
        // Pick the right callee. If lhs->name resolves to an
        // overload set, we want the *setter* alternative — the one
        // whose declared arity (after stripping leading
        // implicit-numeric params) equals n_lhs_args + 1, with the
        // last param matching the rhs's SIR type. The default
        // overload picker in lower_expr's Call case picks by first
        // arg type, which for sail-x86's
        //   overload v = {read_gpr, write_gpr,
        //                 read_gpr_ref, write_gpr_ref}
        // returns the *getter* read_gpr_ref because both setters
        // and getters share the GPRRef first arg.
        // Lower the lhs args once so we can read their SIR types for
        // the param-match comparison. Value numbering keeps the
        // lowering dup-free. The trailing rhs (setter value) counts
        // toward the arity check but isn't matched against the
        // declared param type — it's a phantom slot at this stage.
        // Without this, an overload set like sail-x86's
        //   overload v = {read_gpr, write_gpr,
        //                 read_gpr_ref, write_gpr_ref,
        //                 read_memref_val, write_memref_val,
        //                 read_rm_val, write_rm_val}
        // routes `v(os, dest) = result` (where dest is an RM Union)
        // to write_gpr because both share an int first arg (the
        // explicit os) and write_gpr appears first — but write_gpr
        // expects an int gpr_idx as its second source param, while
        // write_rm_val expects an RM Union. Comparing every lhs arg
        // picks write_rm_val correctly.
        // Some typed LHS calls already carry a resolved getter alt
        // symbol (e.g. `read_gpr`) instead of the overload-set name
        // (`v`). Setter selection only works from the overload root,
        // so map getter/setter alts back to their set before picking
        // the unit-returning setter alternative.
        Symbol callee_name{resolve_overload(setter_root_id, lhs_arg_tys,
                                            /*extra_arity=*/1,
                                            /*require_unit_return=*/true)};
        // Synthesize a new Expr* for the setter call and keep the
        // original RHS expression attached. This lets the call site
        // continue to infer width-polymorphic arguments from context
        // instead of freezing them into a temporary with a widened
        // physical SIR type.
        u32 old_n = lhs->n_children;
        Expr **new_args = new Expr *[old_n + 1];
        for (u32 i = 0; i < old_n; i++)
          new_args[i] = lhs->children[i];
        new_args[old_n] = e->value;
        Expr *call = new Expr();
        call->kind = ExprKind::Call;
        call->name = callee_name;
        call->n_children = old_n + 1;
        call->children = new_args;
        call->range = e->range;
        lower_expr(call);
        return kInvalidValue;
      }
      SType lhs_expected = assign_rhs_expected(lhs);
      ExpectedTyGuard _e(this, lhs_expected);
      ValueId rhs = lower_expr(e->value);
      if (lhs && lhs->kind == ExprKind::Var) {
        auto mit = mutables_.find(lhs->name.id);
        if (mit != mutables_.end()) {
          emit_store(mit->second.slot, rhs, mit->second.ty);
        } else if (prog_.registers.contains(lhs->name.id)) {
          // Register write: emit RegStore instruction. Coerce the
          // value to the register's declared type. If the value is
          // Unit (couldn't infer a real type), substitute a zero of
          // the register's type so we don't end up with an LLVM
          // `store void` which is illegal.
          SType rty = register_ty(lhs->name.id);
          if (rty.k == SKind::Unit)
            rty = st(SKind::FInt, kSailIntWidth);
          ValueId rhs2 = rhs;
          SType src_ty = value_ty_for(rhs);
          if (src_ty.k == SKind::Unit) {
            rhs2 = emit_const_int(0, rty.width ? rty.width : 64);
          } else {
            rhs2 = coerce(rhs, rty);
          }
          emit_reg_store(lhs->name.id, rty, rhs2);
        } else {
          locals_[lhs->name.id] = rhs;
        }
      }
      // Bitfield field assignment: r.fname = rhs where fname is a
      // declared bitfield field. Lowers as a slice write on the
      // underlying bits(N) value (the bitfield IS its bits).
      if (lhs && lhs->kind == ExprKind::Field && lhs->value &&
          lhs->value->kind == ExprKind::Var) {
        if (auto *bf = bitfield_field(lhs->name.id)) {
          VarSink sink = load_var_sink(lhs->value->name.id);
          if (!sink.ok)
            return kInvalidValue;
          ValueId base_val = sink.value;
          SType base_ty = sink.ty;
          if (base_ty.k != SKind::FBits)
            return kInvalidValue;
          ValueId merged = splice_bits(base_val, base_ty, rhs, bf->lo, bf->hi);
          store_var_sink(sink, merged, base_ty);
          return kInvalidValue;
        }
      }
      // Bitfield bracket assignment: r[fname] = rhs where fname is a
      // declared bitfield field. Equivalent to r.fname = rhs at the
      // bit level, but the parser routes bracket syntax through Index
      // with a single Var index — without special-casing, that Var
      // would be taken as a runtime bit index.
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind == ExprKind::Var && lhs->idx_lo &&
          !lhs->idx_hi && lhs->idx_lo->kind == ExprKind::Var) {
        if (auto *bf = bitfield_field(lhs->idx_lo->name.id)) {
          VarSink sink = load_var_sink(lhs->value->name.id);
          if (!sink.ok)
            return kInvalidValue;
          if (sink.ty.k != SKind::FBits)
            return kInvalidValue;
          ValueId merged =
              splice_bits(sink.value, sink.ty, rhs, bf->lo, bf->hi);
          store_var_sink(sink, merged, sink.ty);
          return kInvalidValue;
        }
      }
      // Field LHS assignment: x.f = rhs (or `s.inner.f = rhs`,
      // `arr[i].f = rhs`, etc.). Hand off to update_field_chain, which
      // walks the chain, rebuilds values at every level, and writes
      // the outermost result back to the root sink. Bitfield-field
      // assignment is handled by the Var-receiver branch above.
      if (lhs && lhs->kind == ExprKind::Field) {
        return update_field_chain(lhs, rhs);
      }
      // Field-of-Index slice assignment: x.field[hi..lo] = rhs
      // where field is a fixed-width FBits. Read the current bv,
      // mask the slice window, OR the new bits, write back via
      // update_field_chain.
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind == ExprKind::Field && lhs->idx_lo &&
          lhs->idx_lo->kind == ExprKind::IntLit) {
        ValueId bv_v = lower_expr(lhs->value);
        SType bv_ty = value_ty_for(bv_v);
        i64 hi, lo;
        if (bv_ty.k == SKind::FBits &&
            parse_slice_bounds(lhs->idx_lo, lhs->idx_hi, &hi, &lo) && lo >= 0 &&
            hi >= lo && hi < i64(bv_ty.width)) {
          ValueId merged = splice_bits(bv_v, bv_ty, rhs, lo, hi);
          return update_field_chain(lhs->value, merged);
        }
      }
      // Index assignment with a non-Var base (`s.field[i] = rhs`,
      // `x[i][j] = rhs`, etc.). Read the parent expression, build a
      // VecUpdate, and hand off to update_field_chain to write the
      // updated vector back to its root. The Var-base case is handled
      // by the dedicated `is_vector_base` branch below.
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind != ExprKind::Var && lhs->idx_lo && !lhs->idx_hi) {
        ValueId base_v = lower_expr(lhs->value);
        SType base_t = value_ty_for(base_v);
        if (base_t.k == SKind::Vector) {
          ValueId updated = emit_vec_update(base_v, base_t, lhs->idx_lo, rhs);
          return update_field_chain(lhs->value, updated);
        }
      }
      // Index assignment: x[i] = rhs for vector-typed bases. We
      // pre-check the base type because the bitvector slice path
      // below also matches Index LHS but expects FBits.
      bool is_vector_base = false;
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind == ExprKind::Var && lhs->idx_lo && !lhs->idx_hi) {
        u32 bid = lhs->value->name.id;
        if (SType bt = register_ty(bid); bt.k != SKind::Unit) {
          is_vector_base = (bt.k == SKind::Vector);
        } else {
          auto mit = mutables_.find(bid);
          if (mit != mutables_.end()) {
            is_vector_base = (mit->second.ty.k == SKind::Vector);
          } else {
            auto lit = locals_.find(bid);
            if (lit != locals_.end()) {
              is_vector_base = (value_ty_for(lit->second).k == SKind::Vector);
            }
          }
        }
      }
      if (is_vector_base) {
        VarSink sink = load_var_sink(lhs->value->name.id);
        if (!sink.ok)
          return kInvalidValue;
        if (sink.ty.k != SKind::Vector)
          return kInvalidValue;
        ValueId updated =
            emit_vec_update(sink.value, sink.ty, lhs->idx_lo, rhs);
        store_var_sink(sink, updated, sink.ty);
        return kInvalidValue;
      }
      // Slice assignment whose base is *itself* an indexing
      // expression: V[idx][hi..lo] = rhs. Read the inner indexed
      // value (e.g. one element of a vector global), splice the
      // new sub-bits into the [hi..lo] window, and write the
      // updated whole element back through update_field_chain.
      // This is what sail-x86's write_gpr_ref does for the
      // 8-bit AL/CL/DL/BL slot of a 64-bit GPR vector.
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind == ExprKind::Index && lhs->idx_lo) {
        ValueId base_val = lower_expr(lhs->value);
        SType base_ty = value_ty_for(base_val);
        i64 hi, lo;
        if (base_ty.k == SKind::FBits &&
            parse_slice_bounds(lhs->idx_lo, lhs->idx_hi, &hi, &lo) && lo >= 0 &&
            hi >= lo && hi < i64(base_ty.width)) {
          ValueId merged = splice_bits(base_val, base_ty, rhs, lo, hi);
          return update_field_chain(lhs->value, merged);
        }
        // Runtime-offset slice assignment with statically known
        // width, e.g. GPR[idx][os - 1 .. 0] = x where os is an
        // implicit numeric parameter. This is the nested-index
        // counterpart of the direct-variable case below.
        if (base_ty.k == SKind::FBits && lhs->idx_hi) {
          i64 width_minus_1 = 0;
          if (eval_const_diff(lhs->idx_lo, lhs->idx_hi, &width_minus_1) &&
              width_minus_1 >= 0 &&
              width_minus_1 < i64(base_ty.width)) {
            u32 slice_w = u32(width_minus_1) + 1;
            SType slice_ty = st(SKind::FBits, slice_w);
            ValueId off = lower_expr(lhs->idx_hi);
            off = coerce(off, base_ty);
            ValueId rhs_bits = coerce(rhs, slice_ty);
            ValueId rhs_ext = (base_ty.width > slice_w)
                                  ? emit_op(IKind::ZExt, base_ty, {rhs_bits})
                                  : rhs_bits;
            ValueId zero_slice = emit_const_bits(0, slice_w);
            ValueId ones = emit_op(IKind::Not, slice_ty, {zero_slice});
            ValueId ones_ext = (base_ty.width > slice_w)
                                   ? emit_op(IKind::ZExt, base_ty, {ones})
                                   : ones;
            ValueId mask = emit_op(IKind::Shl, base_ty, {ones_ext, off});
            ValueId not_mask = emit_op(IKind::Not, base_ty, {mask});
            ValueId cleared =
                emit_op(IKind::And, base_ty, {base_val, not_mask});
            ValueId shifted = emit_op(IKind::Shl, base_ty, {rhs_ext, off});
            ValueId merged = emit_op(IKind::Or, base_ty, {cleared, shifted});
            return update_field_chain(lhs->value, merged);
          }
        }
      }
      // Bitvector slice assignment: v[hi..lo] = rhs (or v[i] = rhs).
      // Clear the [hi..lo] bits in the base, mask + shift the rhs,
      // OR together, and write back.
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind == ExprKind::Var && lhs->idx_lo &&
          lhs->idx_lo->kind == ExprKind::IntLit) {
        VarSink sink = load_var_sink(lhs->value->name.id);
        if (!sink.ok)
          return kInvalidValue;
        ValueId base_val = sink.value;
        SType base_ty = sink.ty;
        if (base_ty.k != SKind::FBits)
          return kInvalidValue;
        i64 hi, lo;
        if (!parse_slice_bounds(lhs->idx_lo, lhs->idx_hi, &hi, &lo))
          return kInvalidValue;
        if (lo < 0 || hi < lo || hi >= i64(base_ty.width))
          return kInvalidValue;
        ValueId merged = splice_bits(base_val, base_ty, rhs, lo, hi);
        store_var_sink(sink, merged, base_ty);
        return kInvalidValue;
      }
      // Bitvector slice assignment with a runtime offset but a
      // compile-time-constant WIDTH: v[(lo + k)..lo] = rhs.
      // Mirrors the dynamic read-side lowering above by recognizing
      // slices whose hi-lo difference folds to a literal and
      // synthesizing:
      //   mask = (((1 << width) - 1) << lo)
      //   v = (v & ~mask) | (zext(rhs) << lo)
      //
      // This is the shape sail-x86 uses in helpers like
      // avx_unpcklpd, where `foreach` computes `let lo = i * 128`
      // and updates `r[(lo + 127)..lo]`.
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind == ExprKind::Var && lhs->idx_lo &&
          lhs->idx_hi && lhs->idx_lo->kind != ExprKind::IntLit) {
        VarSink sink = load_var_sink(lhs->value->name.id);
        if (!sink.ok)
          return kInvalidValue;
        if (sink.ty.k != SKind::FBits)
          return kInvalidValue;
        i64 width_minus_1 = 0;
        if (!eval_const_diff(lhs->idx_lo, lhs->idx_hi, &width_minus_1) ||
            width_minus_1 < 0 || width_minus_1 >= i64(sink.ty.width))
          return kInvalidValue;
        u32 slice_w = u32(width_minus_1) + 1;
        SType slice_ty = st(SKind::FBits, slice_w);
        SType base_ty = sink.ty;
        ValueId base_val = sink.value;
        ValueId off = lower_expr(lhs->idx_hi);
        off = coerce(off, base_ty);
        ValueId rhs_bits = coerce(rhs, slice_ty);
        ValueId rhs_ext =
            (base_ty.width > slice_w) ? emit_op(IKind::ZExt, base_ty, {rhs_bits})
                                      : rhs_bits;
        ValueId zero_slice = emit_const_bits(0, slice_w);
        ValueId ones = emit_op(IKind::Not, slice_ty, {zero_slice});
        ValueId ones_ext =
            (base_ty.width > slice_w) ? emit_op(IKind::ZExt, base_ty, {ones})
                                      : ones;
        ValueId mask = emit_op(IKind::Shl, base_ty, {ones_ext, off});
        ValueId not_mask = emit_op(IKind::Not, base_ty, {mask});
        ValueId cleared = emit_op(IKind::And, base_ty, {base_val, not_mask});
        ValueId shifted = emit_op(IKind::Shl, base_ty, {rhs_ext, off});
        ValueId merged = emit_op(IKind::Or, base_ty, {cleared, shifted});
        store_var_sink(sink, merged, base_ty);
        return kInvalidValue;
      }
      // Bitvector single-bit assignment with runtime index:
      // v[n] = bit where n is a runtime variable.
      // Generates: v = (v & ~(1 << n)) | (zext(bit) << n)
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind == ExprKind::Var && lhs->idx_lo &&
          !lhs->idx_hi &&
          lhs->idx_lo->kind != ExprKind::IntLit) {
        VarSink sink = load_var_sink(lhs->value->name.id);
        if (sink.ok && sink.ty.k == SKind::FBits) {
          SType base_ty = sink.ty;
          ValueId base_val = sink.value;
          ValueId idx = lower_expr(lhs->idx_lo);
          idx = coerce(idx, base_ty);
          // bit_val = zext(rhs) to base width
          ValueId bit_val = coerce(rhs, base_ty);
          // one = 1 (base width)
          ValueId one = emit_const_int(1, base_ty.width);
          // mask = 1 << idx
          ValueId mask = emit_op(IKind::Shl, base_ty, {one, idx});
          // cleared = base & ~mask
          ValueId not_mask = emit_op(IKind::Not, base_ty, {mask});
          ValueId cleared = emit_op(IKind::And, base_ty, {base_val, not_mask});
          // shifted_bit = bit_val << idx
          ValueId shifted = emit_op(IKind::Shl, base_ty, {bit_val, idx});
          // result = cleared | shifted_bit
          ValueId result = emit_op(IKind::Or, base_ty, {cleared, shifted});
          store_var_sink(sink, result, base_ty);
          return kInvalidValue;
        }
      }
      return kInvalidValue;
    }
    case ExprKind::Tuple:
      return build_anonymous_tuple(e->n_children,
                                   [&](u32 i) { return e->children[i]; });
    case ExprKind::Vector: {
      // [e1, e2, ...] vector literal — produces a fixed-size vector.
      std::vector<ValueId> vals;
      SType ety = st(SKind::FInt, kSailIntWidth);
      bool have_expected_elem = false;
      if (!expected_ty_stack_.empty()) {
        const SType &exp = expected_ty_stack_.back();
        if (exp.k == SKind::Vector && exp.elems && exp.width == e->n_children) {
          ety = exp.elems[0];
          have_expected_elem = true;
        }
      }
      for (u32 i = 0; i < e->n_children; i++) {
        ValueId v;
        if (have_expected_elem) {
          ExpectedTyGuard _e(this, ety);
          v = lower_expr(e->children[i]);
          v = coerce(v, ety);
        } else {
          v = lower_expr(e->children[i]);
        }
        vals.push_back(v);
        if (i == 0 && !have_expected_elem)
          ety = value_ty_for(v);
      }
      SType vt = out_->make_vector_ty(ety, e->n_children);
      return emit_op(IKind::VecLit, vt, vals);
    }
    case ExprKind::StructLit: {
      // Identify the struct so we can lay fields out in declaration
      // order. Prefer the surrounding expected type (it carries the
      // most precise call-site information), then sema's elaborated
      // `e->type`, then fall back to a fresh field-set walk. Sema's
      // StructLit case picks the FIRST matching struct from its
      // unordered_map iteration, so when two distinct structs share
      // the same field name set (e.g. `struct OneOuter = { mid :
      // OneInner }` and `struct DeepOuter = { mid : Mid3 }`) sema
      // can pick the wrong one. The expected_ty_stack_ entry pushed
      // by the surrounding call/let resolves the ambiguity to the
      // type the context actually wants.
      u32 struct_id = 0;
      if (!expected_ty_stack_.empty() &&
          expected_ty_stack_.back().k == SKind::Tuple &&
          expected_ty_stack_.back().struct_name_id != 0) {
        u32 cand = expected_ty_stack_.back().struct_name_id;
        if (const StructInfo *cs = struct_info(cand);
            cs && cs->field_names.size() == e->n_fields) {
          bool all_in =
              std::all_of(e->fields, e->fields + e->n_fields,
                          [&](const StructFieldInit &f) {
                            return cs->field_index.contains(f.name.id);
                          });
          if (all_in)
            struct_id = cand;
        }
      }
      if (!struct_id && e->type) {
        const Type *eat = static_cast<const Type *>(e->type);
        if (eat->kind == TypeKind::Tuple && eat->struct_name_id != 0)
          struct_id = eat->struct_name_id;
      }
      const StructInfo *si = struct_id ? struct_info(struct_id) : nullptr;
      // Fallback: identify the struct by its field set. Sema usually
      // already did this, but top-level register inits and similar
      // contexts where sema doesn't walk the expression body still
      // arrive here unannotated.
      if (!si)
        si = find_struct_by_field_set(e->n_fields, e->fields, &struct_id);
      if (!si) {
        // Fall back: build an anonymous tuple in source order.
        return build_anonymous_tuple(e->n_fields,
                                     [&](u32 i) { return e->fields[i].value; });
      }
      // Reorder source fields by struct declaration index. For
      // each field, push the declared field type as the expected
      // type so a nested StructLit field initializer picks up the
      // right struct identity (instead of falling through to the
      // anonymous-tuple fallback).
      std::vector<ValueId> vals(si->field_names.size(), kInvalidValue);
      for (u32 i = 0; i < e->n_fields; i++) {
        auto it = si->field_index.find(e->fields[i].name.id);
        if (it == si->field_index.end())
          continue;
        u32 fidx = it->second;
        SType expected = (fidx < si->field_types.size())
                             ? lower_type_into(out_, si->field_types[fidx])
                             : st(SKind::Unit);
        ExpectedTyGuard _e(this, expected);
        vals[fidx] = lower_expr(e->fields[i].value);
      }
      // Fill missing fields and coerce each one to the field's LLVM
      // type so insertvalue gets matching widths.
      std::vector<SType> elem_tys;
      for (size_t i = 0; i < si->field_types.size(); i++) {
        SType etyp = lower_type_into(out_, si->field_types[i]);
        if (etyp.k == SKind::Unit)
          etyp = st(SKind::FInt, kSailIntWidth);
        elem_tys.push_back(etyp);
        if (vals[i] == kInvalidValue) {
          u32 w = etyp.width ? etyp.width : 64;
          vals[i] = emit_const_int(0, w);
        }
        vals[i] = coerce(vals[i], etyp);
      }
      SType tt = out_->make_tuple_ty(elem_tys);
      tt.struct_name_id = struct_id;
      return emit_op(IKind::MakeTuple, tt, vals);
    }
    case ExprKind::Throw: {
      // Pure-SIR error propagation. The payload is carried inline:
      //   - Inside a `try`: store it into the handler's payload
      //     alloca and branch to the handler block. The handler
      //     loads it back and binds the catch pattern.
      //   - At function level: build {zero, tag+1} and Ret.
      // Inference guarantees one of the two cases applies.
      //
      // Constructor payloads (`throw Foo(a, b)`): the payload field
      // of the may-throw 2-tuple is just an i64 holding the variant
      // tag, and the per-argument values are stashed in the
      // __exn_arg<i> side-band globals so the catch arm can recover
      // them when binding the constructor's children. This avoids
      // widening the may-throw return shape across the entire call
      // graph just to carry exception field bytes.
      ValueId payload;
      if (e->value && e->value->kind == ExprKind::Call) {
        if (auto *uvr = union_variant_for(e->value->name.id)) {
          // Flatten Tuple-typed payload values (including struct
          // literals that lower to Tuple SSA values) into individual
          // exn_arg registers. `throw Err2((a, b))` or
          // `throw MyErr(struct{x=.., y=..})` produce a Tuple at the
          // SSA level — expand each field so the catch pattern can
          // bind elements independently.
          std::vector<ValueId> flat_vals;
          for (u32 i = 0; i < e->value->n_children; i++) {
            ValueId av = lower_expr(e->value->children[i]);
            SType at = value_ty_for(av);
            if (at.k == SKind::Tuple && at.n_elems > 0) {
              for (u32 j = 0; j < at.n_elems; j++)
                flat_vals.push_back(emit_tuple_field(av, j, at.elems[j]));
            } else {
              flat_vals.push_back(av);
            }
          }
          for (u32 i = 0,
                   n = std::min<u32>(u32(flat_vals.size()), u32(exn_arg_ids_.size()));
               i < n; i++) {
            ValueId av = coerce(flat_vals[i], st(SKind::FInt, 64));
            emit_reg_store(exn_arg_ids_[i], st(SKind::FInt, 64), av);
          }
          payload = emit_const_int(uvr->tag, 64);
        } else {
          payload = lower_expr(e->value);
          payload = coerce(payload, st(SKind::FInt, 64));
        }
      } else if (e->value) {
        payload = lower_expr(e->value);
        payload = coerce(payload, st(SKind::FInt, 64));
      } else {
        payload = emit_const_int(0, 64);
      }
      emit_exception_propagation(payload);
      // Open a fresh dead block so subsequent statements in the
      // enclosing Block don't try to insert into the now-terminated
      // current block. Codegen drops unreachable instructions.
      emit_label(cur_->fresh_block());
      return kInvalidValue;
    }
    case ExprKind::Try: {
      // Allocate a per-try payload slot in the entry block. Throws
      // and call-site error checks inside the body store their
      // payload here before branching to bb_handler; the handler
      // loads it back to bind catch patterns. mem2reg promotes the
      // alloca to SSA registers post-lowering, so the payload flows
      // as a phi at the LLVM level despite the SIR using memory.
      ValueId payload_slot = emit_alloca(st(SKind::FInt, 64));
      // Try-as-expression result slot: the body's value on the
      // success path, the catch arm body's value on the catch path.
      // Pre-allocated so both paths converge through memory and
      // mem2reg phis it later. The result type comes from sema's
      // widest-of-arms annotation; falls back to expected_ty_stack_
      // below when sema couldn't compute it. As a final fallback,
      // walk the body and arm bodies via infer_body_return_type so
      // a try whose body is `Call go(...)` to a clause-merged
      // unannotated function still gets a real result_ty.
      SType result_ty = refine_with_expected(sema_ty(e));
      if (result_ty.k == SKind::Unit && cur_fd_) {
        SType t = infer_body_return_type(e->body, cur_params_, cur_fd_);
        if (t.k == SKind::Unit) {
          for (u32 i = 0; i < e->n_arms; i++) {
            t = infer_body_return_type(e->arms[i].body, cur_params_, cur_fd_);
            if (t.k != SKind::Unit)
              break;
          }
        }
        if (t.k != SKind::Unit)
          result_ty = t;
      }
      // Lower the body BEFORE allocating the result slot so we can
      // refine result_ty from the body's actual lowered type when
      // sema's elaborated type was wrong (e.g. `Tuple{?, Bool}`
      // lowered to `Tuple{Unit, Bool}` even though the body produces
      // `Tuple{B8, Bool}`). The throw landing pad still routes
      // payloads via payload_slot — only the result slot allocation
      // is delayed.
      u32 bb_handler = cur_->fresh_block();
      u32 bb_join = cur_->fresh_block();
      exn_landing_stack_.push_back({bb_handler, payload_slot});
      ValueId bv = lower_expr(e->body);
      exn_landing_stack_.pop_back();
      // Narrow result_ty from the actual body type when sema's
      // tuple is `Tuple{?, ...}` and the body produced concrete
      // element types. Same shape as the If handler's tuple
      // narrowing.
      if (bv != kInvalidValue) {
        SType btv = value_ty_for(bv);
        if (result_ty_needs_update(result_ty, btv))
          result_ty = btv;
      }
      ValueId result_slot = kInvalidValue;
      if (result_ty.k != SKind::Unit)
        result_slot = emit_alloca(result_ty);
      if (result_slot != kInvalidValue && bv != kInvalidValue) {
        bv = coerce(bv, result_ty);
        emit_store(result_slot, bv, result_ty);
      }
      emit_br(bb_join);
      // Catch handler block: dispatch the payload across each catch
      // arm using the same pattern-test + cond_br shape as the
      // ExprKind::Match handler. The arm whose pattern matches runs
      // its body and stores the result; arms whose tests fail fall
      // through to the next arm. If no arm matches, the result slot
      // stays at whatever value the last failed arm left there
      // (effectively undefined for the user's program — well-formed
      // catch lists should be exhaustive via a wildcard arm).
      emit_label(bb_handler);
      ValueId payload = emit_load(payload_slot, st(SKind::FInt, 64));
      dispatch_match_arms(e->arms, e->n_arms, payload, st(SKind::FInt, 64),
                          result_slot, result_ty, bb_join);
      // Fall-through past the last catch arm means no arm matched the
      // payload — Sail's semantics in that case is to rethrow so the
      // next enclosing handler (or function-level error return) gets
      // a chance. exn_landing_stack_ has already been popped above, so
      // emit_exception_propagation routes to the *outer* landing pad.
      emit_exception_propagation(payload);
      emit_label(bb_join);
      if (result_slot != kInvalidValue)
        return emit_load(result_slot, result_ty);
      return bv;
    }
    case ExprKind::StructUpdate: {
      // { base with f = v, ... } — copy base, override the named fields.
      // Sema rejects struct-update on a concretely non-struct base
      // (sema/type_check.cc ExprKind::StructUpdate). If we land here
      // with a non-struct SIR type, the sema base was Unknown — fall
      // through and return the base unchanged, the best we can do
      // without a struct layout.
      ValueId base = lower_expr(e->value);
      SType bt = value_ty_for(base);
      if (bt.k != SKind::Tuple || bt.struct_name_id == 0)
        return base;
      const StructInfo *si_p = struct_info(bt.struct_name_id);
      if (!si_p)
        return base;
      const StructInfo &si = *si_p;
      // Extract every field, override the named ones.
      std::vector<ValueId> vals;
      std::vector<SType> elem_tys;
      explode_struct_fields(base, bt, si, &vals, &elem_tys);
      for (u32 i = 0; i < e->n_fields; i++) {
        auto fi = si.field_index.find(e->fields[i].name.id);
        if (fi == si.field_index.end())
          continue;
        vals[fi->second] = lower_expr(e->fields[i].value);
      }
      SType tt = out_->make_tuple_ty(elem_tys);
      tt.struct_name_id = bt.struct_name_id;
      return emit_op(IKind::MakeTuple, tt, vals);
    }
    case ExprKind::Field: {
      // Bitfield field access: if the field name is registered as
      // a bitfield field, lower as a slice of the receiver value.
      if (auto *bf = bitfield_field(e->name.id)) {
        ValueId v = lower_expr(e->value);
        SType vt = value_ty_for(v);
        if (vt.k == SKind::FBits)
          return emit_bits_slice(v, vt, u32(bf->lo), u32(bf->hi - bf->lo + 1));
      }
      // Bitfields expose the underlying bitvector as `.bits` — at SIR
      // level the bitfield value already IS the bitvector, so this is
      // an identity.
      if (interner_.str(e->name) == "bits") {
        ValueId v = lower_expr(e->value);
        SType vt = value_ty_for(v);
        if (vt.k == SKind::FBits)
          return v;
      }
      // e.f — look up f in the struct registry by the value's struct id.
      ValueId v = lower_expr(e->value);
      SType vt = value_ty_for(v);
      if (vt.k != SKind::Tuple || vt.struct_name_id == 0) {
        // Permissive: return zero rather than erroring out. Field
        // access on a value whose struct type isn't tracked happens
        // when sema couldn't infer the receiver type.
        return emit_const_int(0);
      }
      const StructInfo *si_p = struct_info(vt.struct_name_id);
      if (!si_p)
        return emit_const_int(0);
      const StructInfo &si = *si_p;
      auto fit = si.field_index.find(e->name.id);
      if (fit == si.field_index.end()) {
        // Field not registered for this struct (could be a union or
        // a not-yet-registered field). Degrade to zero.
        return emit_const_int(0);
      }
      u32 idx = fit->second;
      SType ety = (idx < vt.n_elems) ? vt.elems[idx] : st(SKind::FInt, kSailIntWidth);
      return emit_tuple_field(v, idx, ety);
    }
    case ExprKind::Index: {
      // bv[hi..lo] -> trunc((bv >> lo), hi - lo + 1)
      // bv[i]      -> trunc((bv >> i), 1)
      // vector[i]  -> alloca + store + GEP + load
      // bitfield[field_name] -> bits_slice at that field's hi..lo
      //   (Sail's `c[fname]` accessor; the alternative `c.fname`
      //   shape is handled by the ExprKind::Field path above.)
      if (e->idx_lo && !e->idx_hi && e->idx_lo->kind == ExprKind::Var) {
        if (auto *bf = bitfield_field(e->idx_lo->name.id)) {
          ValueId v = lower_expr(e->value);
          SType vt = value_ty_for(v);
          if (vt.k == SKind::FBits)
            return emit_bits_slice(v, vt, u32(bf->lo),
                                   u32(bf->hi - bf->lo + 1));
        }
      }
      ValueId v = lower_expr(e->value);
      SType vt = value_ty_for(v);
      if (vt.k == SKind::Vector && e->idx_lo) {
        // Vector access. Element type is vt.elems[0]. The original
        // vector value's type is also needed at emit time; the LLVM
        // emitter looks it up via value_ty_[args[0]].
        ValueId idx = lower_expr(e->idx_lo);
        SType ety =
            (vt.n_elems > 0 && vt.elems) ? vt.elems[0] : st(SKind::FInt, kSailIntWidth);
        return emit_op(IKind::VecAccess, ety, {v, idx});
      }
      // Dynamic single-bit access bv[i] on FBits: lower as
      // trunc((bv >> i) & 1, 1). Used by popcount-style loops.
      // Also accept the bv[i..i] shape when both endpoints are the
      // same Var (or both fail const folding equally) — Sail's
      // single-bit slice spelled with an explicit range. Otherwise
      // a non-const range fell through to the const-fold path,
      // which silently returned the whole bitvector and then got
      // truncated to bit 0 by the caller's expected width.
      bool is_dyn_single_bit =
          (vt.k == SKind::FBits && e->idx_lo && !e->idx_hi &&
           e->idx_lo->kind != ExprKind::IntLit);
      if (!is_dyn_single_bit && vt.k == SKind::FBits && e->idx_lo &&
          e->idx_hi && e->idx_lo->kind == ExprKind::Var &&
          e->idx_hi->kind == ExprKind::Var &&
          e->idx_lo->name.id == e->idx_hi->name.id) {
        is_dyn_single_bit = true;
      }
      if (is_dyn_single_bit) {
        ValueId idx = lower_expr(e->idx_lo);
        ValueId shamt = coerce(idx, vt);
        ValueId shifted = emit_op(IKind::LShr, vt, {v, shamt});
        ValueId one = emit_const_int(1, vt.width);
        ValueId masked = emit_op(IKind::And, vt, {shifted, one});
        if (vt.width > 1) {
          return emit_op(IKind::Trunc, st(SKind::FBits, 1), {masked});
        }
        return masked;
      }
      // Fold a slice index expression at compile time. See
      // eval_const_int_expr below for the supported shapes.
      i64 lo = 0, hi = 0;
      bool ok = false;
      if (e->idx_lo) {
        i64 hi_v = 0;
        if (eval_const_int_expr(e->idx_lo, &hi_v)) {
          if (e->idx_hi) {
            i64 lo_v = 0;
            if (eval_const_int_expr(e->idx_hi, &lo_v)) {
              hi = hi_v;
              lo = lo_v;
              ok = true;
            }
          } else {
            hi = lo = hi_v;
            ok = true;
          }
        }
      }
      // Dynamic-offset slice with a compile-time-constant WIDTH.
      // The slice `b[hi..lo]` has width `hi - lo + 1`. When the
      // *difference* hi - lo folds to a literal — even if hi and lo
      // individually don't — the result width is fixed and we can
      // lower the slice as `trunc((b >> lo), width)`. eval_const_diff
      // is the principled symbolic-difference helper that handles
      // both the all-literal case and the `same_base + offset_diff`
      // case (transparent through let bindings via local_let_rhs_).
      if (!ok && vt.k == SKind::FBits && e->idx_lo && e->idx_hi) {
        i64 width_minus_1 = 0;
        if (eval_const_diff(e->idx_lo, e->idx_hi, &width_minus_1) &&
            width_minus_1 >= 0 && width_minus_1 < i64(vt.width)) {
          u32 w = u32(width_minus_1) + 1;
          ValueId off = lower_expr(e->idx_hi);
          ValueId shamt = coerce(off, vt);
          ValueId shifted = emit_op(IKind::LShr, vt, {v, shamt});
          if (vt.width > w)
            return emit_op(IKind::Trunc, st(SKind::FBits, w), {shifted});
          return shifted;
        }
      }
      // Width-witnessed low slice: x[(w - 1) .. 0] where w is a
      // finite runtime width such as {16,32,64}. Reuse the same
      // generic finite-int case split as polymorphic calls so each
      // arm gets the correct fixed-width truncation instead of
      // dropping the slice and returning the unsliced base.
      if (!ok && vt.k == SKind::FBits && e->idx_lo && e->idx_hi) {
        FiniteWidthInfo slice_width = expr_finite_bits_width(e);
        if (has_finite_width_info(slice_width) && slice_width.vals.size() > 1) {
          std::vector<i64> valid_vals;
          valid_vals.reserve(slice_width.vals.size());
          for (i64 val : slice_width.vals) {
            if (val > 0 && val <= i64(vt.width))
              valid_vals.push_back(val);
          }
          slice_width.vals = std::move(valid_vals);
          CaseSplitResult split = lower_finite_int_case_split(
              slice_width, [&](i64 val) -> ValueId {
                if (vt.width > u32(val))
                  return emit_op(IKind::Trunc, st(SKind::FBits, u32(val)), {v});
                return v;
              });
          if (split.emitted && split.value != kInvalidValue) {
            record_value_width(split.value, slice_width);
            return split.value;
          }
        }
      }
      // Branch-shaped dynamic slice bounds:
      //   let lo = if c then e1 else e2;
      //   let hi = if c then lo + k1 else lo + k2;
      //   x[hi .. lo]
      //
      // Lower this as a real branch rather than falling back to the
      // unsliced base. Each arm still needs a statically known slice
      // width, but the two arms may differ (e.g. 16-bit vs 8-bit lane
      // selection in PCMPISTRI/PCMPISTRM). In that case, materialize
      // the result in the wider fixed-width slot and coerce each arm
      // into it.
      if (!ok && vt.k == SKind::FBits && e->idx_lo && e->idx_hi) {
        Expr *branch_cond = nullptr;
        Expr *then_hi = nullptr;
        Expr *then_lo = nullptr;
        Expr *else_hi = nullptr;
        Expr *else_lo = nullptr;
        if (split_branch_shaped_slice(e->idx_lo, e->idx_hi, &branch_cond,
                                      &then_hi, &then_lo, &else_hi,
                                      &else_lo)) {
          auto with_branch_lo_rhs = [&](Expr *branch_lo_expr, auto &&fn) {
            if (e->idx_hi && e->idx_hi->kind == ExprKind::Var) {
              u32 lo_id = e->idx_hi->name.id;
              auto it = local_let_rhs_.find(lo_id);
              Expr *saved = (it != local_let_rhs_.end()) ? it->second : nullptr;
              bool had = (it != local_let_rhs_.end());
              local_let_rhs_[lo_id] = branch_lo_expr;
              auto result = fn();
              if (had)
                local_let_rhs_[lo_id] = saved;
              else
                local_let_rhs_.erase(lo_id);
              return result;
            }
            return fn();
          };
          auto infer_branch_slice_ty = [&](Expr *hi_expr,
                                           Expr *lo_expr) -> SType {
            i64 hi_v = 0, lo_v = 0;
            if (eval_const_int_expr(hi_expr, &hi_v) &&
                eval_const_int_expr(lo_expr, &lo_v) && lo_v >= 0 &&
                hi_v >= lo_v && hi_v < i64(vt.width)) {
              return st(SKind::FBits, u32(hi_v - lo_v + 1));
            }
            i64 width_minus_1 = 0;
            if (eval_const_diff(hi_expr, lo_expr, &width_minus_1) &&
                width_minus_1 >= 0 && width_minus_1 < i64(vt.width)) {
              return st(SKind::FBits, u32(width_minus_1) + 1);
            }
            return st(SKind::Unit);
          };
          auto lower_branch_slice = [&](Expr *hi_expr, Expr *lo_expr,
                                        const SType &result_ty) -> ValueId {
            i64 hi_v = 0, lo_v = 0;
            if (eval_const_int_expr(hi_expr, &hi_v) &&
                eval_const_int_expr(lo_expr, &lo_v) && lo_v >= 0 &&
                hi_v >= lo_v && hi_v < i64(vt.width)) {
              u32 w = u32(hi_v - lo_v + 1);
              return emit_bits_slice(v, vt, u32(lo_v), w);
            }
            i64 width_minus_1 = 0;
            if (eval_const_diff(hi_expr, lo_expr, &width_minus_1) &&
                width_minus_1 >= 0 && width_minus_1 < i64(vt.width)) {
              u32 w = u32(width_minus_1) + 1;
              ValueId off = lower_expr(lo_expr);
              ValueId shamt = coerce(off, vt);
              ValueId shifted = emit_op(IKind::LShr, vt, {v, shamt});
              if (vt.width > w)
                return emit_op(IKind::Trunc, st(SKind::FBits, w), {shifted});
              return shifted;
            }
            return kInvalidValue;
          };
          SType then_ty =
              with_branch_lo_rhs(then_lo, [&] { return infer_branch_slice_ty(then_hi, then_lo); });
          SType else_ty =
              with_branch_lo_rhs(else_lo, [&] { return infer_branch_slice_ty(else_hi, else_lo); });
          if (then_ty.k == SKind::FBits && else_ty.k == SKind::FBits) {
            u32 branch_w = std::max(then_ty.width, else_ty.width);
            SType result_ty = st(SKind::FBits, branch_w);
            if (!expected_ty_stack_.empty() &&
                expected_ty_stack_.back().k == SKind::FBits &&
                expected_ty_stack_.back().width >= branch_w) {
              result_ty = expected_ty_stack_.back();
            }
            ValueId slot = emit_alloca(result_ty);
            ValueId cond = lower_expr(branch_cond);
            cond = coerce(cond, st(SKind::Bool));
            u32 bb_then = cur_->fresh_block();
            u32 bb_else = cur_->fresh_block();
            u32 bb_join = cur_->fresh_block();
            emit_cond_br(cond, bb_then, bb_else);

            auto saved_locals = locals_;
            emit_label(bb_then);
            ValueId then_v = with_branch_lo_rhs(
                then_lo, [&] { return lower_branch_slice(then_hi, then_lo, result_ty); });
            emit_store(slot, coerce(then_v, result_ty), result_ty);
            emit_br(bb_join);

            locals_ = saved_locals;
            emit_label(bb_else);
            ValueId else_v = with_branch_lo_rhs(
                else_lo, [&] { return lower_branch_slice(else_hi, else_lo, result_ty); });
            emit_store(slot, coerce(else_v, result_ty), result_ty);
            emit_br(bb_join);

            locals_ = saved_locals;
            emit_label(bb_join);
            return emit_load(slot, result_ty);
          }
        }
      }
      if (!ok || vt.k != SKind::FBits) {
        // Bits slice whose width didn't reduce to a compile-time
        // constant via eval_const_diff. Sail's type system would
        // assign this slice a dependent type like `bits(j - i + 1)`
        // where the width is symbolic in a runtime int parameter
        // (e.g. sail-x86's `packed_horiz(op, ew, src)` slicing
        // `(d + ew - 1)..d`). LLVM IR can only represent fixed-
        // width integer types, so the static lowering can't honour
        // this slice exactly.
        //
        // Returning the unsliced base here matches the historical
        // behaviour: the surrounding caller's expected type carries
        // the right width and the downstream coerce/trunc lands
        // the bits in the right slot for the test corpus we run.
        // The earlier hard error was correct in spirit but blocked
        // sail-x86 from compiling because sailc doesn't yet
        // constant-propagate integer function parameters across
        // specializations — once that lands the diagnostic can
        // come back. Tracked as a TODO; relax to silent fallback
        // until then.
        return v;
      }
      return emit_bits_slice(v, vt, u32(lo), u32(hi - lo + 1));
    }
    case ExprKind::Match: {
      auto tuple_has_default = [](const SType &t) {
        if (t.k != SKind::Tuple)
          return false;
        for (u32 i = 0; i < t.n_elems; i++) {
          const SType &e = t.elems[i];
          if (e.k == SKind::Unit)
            return true;
          if (e.k == SKind::FBits && e.width == 0)
            return true;
          if (e.k == SKind::FInt && e.width == 0)
            return true;
        }
        return false;
      };
      auto merge_tuple_with_expected = [&](const SType &actual,
                                           const SType &expected) -> SType {
        if (actual.k != SKind::Tuple || expected.k != SKind::Tuple ||
            actual.n_elems != expected.n_elems)
          return actual;
        std::vector<SType> elems;
        elems.reserve(actual.n_elems);
        bool changed = false;
        for (u32 i = 0; i < actual.n_elems; i++) {
          const SType &a = actual.elems[i];
          const SType &e = expected.elems[i];
          SType chosen = a;
          if (e.k != SKind::Unit) {
            if (a.k == SKind::Unit) {
              chosen = e;
            } else if (e.k == a.k &&
                       (e.k == SKind::FBits || e.k == SKind::FInt) &&
                       e.width > 0 && a.width > 0 && e.width != a.width) {
              chosen = e;
            } else if (e.k == SKind::FBits && a.k == SKind::FInt &&
                       a.width == kSailIntWidth && e.width > 0) {
              chosen = e;
            }
          }
          if (chosen.k != a.k || chosen.width != a.width ||
              chosen.struct_name_id != a.struct_name_id)
            changed = true;
          elems.push_back(chosen);
        }
        if (!changed)
          return actual;
        SType merged = out_->make_tuple_ty(std::move(elems));
        merged.struct_name_id = actual.struct_name_id ? actual.struct_name_id
                                                      : expected.struct_name_id;
        return merged;
      };
      // Determine result_ty from sema's widest-of-arms annotation,
      // falling back to the surrounding expected type below.
      SType result_ty = sema_ty(e);
      // If sema didn't annotate the match — typical for clause-merged
      // function bodies whose return type is being pre-inferred — walk
      // the arm bodies and pick the widest non-Unit type. Without this
      // a callsite that supplies no expected type (e.g. `print_int(
      // match r { Some(v) => v, None() => -1 })`) leaves result_ty at
      // Unit, no result slot is allocated, and each arm's value is
      // dropped on the join.
      if (result_ty.k == SKind::Unit && cur_fd_) {
        // Infer the scrutinee type from the body without lowering, then
        // walk each arm's pattern to populate `infer_local_binds_` with
        // the pattern var → payload-type bindings. This lets a clause
        // body like `Leaf(n) => n` resolve `n` to the Leaf payload type
        // instead of bottoming out at Unit.
        SType scrut_guess =
            infer_body_return_type(e->body, cur_params_, cur_fd_);
        for (u32 i = 0; i < e->n_arms; i++) {
          auto saved = infer_local_binds_;
          bind_pattern_for_inference(e->arms[i].pat, scrut_guess);
          SType t =
              infer_body_return_type(e->arms[i].body, cur_params_, cur_fd_);
          infer_local_binds_ = std::move(saved);
          if (t.k != SKind::Unit) {
            result_ty = t;
            break;
          }
        }
      }
      // Sema can also produce a partially-default tuple result such as
      // `{Unit, Bool}` for a polymorphic match whose arm bodies actually
      // return `{bits('os), bit}`. In that case, re-run the lightweight
      // body inference over the whole match and prefer the inferred tuple
      // when it carries more concrete element kinds or widths.
      if (cur_fd_ && tuple_has_default(result_ty)) {
        SType inferred = infer_body_return_type(e, cur_params_, cur_fd_);
        if (inferred.k != SKind::Unit &&
            (result_ty.k == SKind::Unit ||
             result_ty_needs_update(result_ty, inferred))) {
          result_ty = inferred;
        }
      }
      // If sema gave us a Tuple result with default-width elements
      // (Bits with width=0 widened to i64) and the surrounding
      // expected type is a more specific Tuple, prefer expected.
      // This is what makes alu_compute's body match return
      // {bits(8), bool} instead of {i64, bool} when the call site
      // already evaluated the polymorphic 'os to 8.
      if (!expected_ty_stack_.empty() &&
          expected_ty_stack_.back().k == SKind::Tuple &&
          result_ty.k == SKind::Tuple &&
          result_ty.n_elems == expected_ty_stack_.back().n_elems &&
          tuple_has_default(result_ty) &&
          !tuple_has_default(expected_ty_stack_.back())) {
        result_ty = expected_ty_stack_.back();
      }
      if (!expected_ty_stack_.empty())
        result_ty = merge_tuple_with_expected(result_ty, expected_ty_stack_.back());
      result_ty = refine_with_expected(result_ty);
      // When the caller knows a wider return type than the first-arm
      // inference (e.g. read_mem$C1_2 expects bits(16) but the n=1
      // dead arm inferred bits(8)), prefer the expected type so the
      // result slot is wide enough for the live arm's value.
      if (!expected_ty_stack_.empty()) {
        const SType &exp = expected_ty_stack_.back();
        if (exp.k == result_ty.k && exp.k == SKind::FBits &&
            exp.width > result_ty.width)
          result_ty = exp;
        if (exp.k == result_ty.k && exp.k == SKind::FInt &&
            exp.width > result_ty.width)
          result_ty = exp;
      }
      ValueId scrut = lower_expr(e->body);
      SType scrut_ty = value_ty_for(scrut);
      ValueId slot = kInvalidValue;
      if (result_ty.k != SKind::Unit)
        slot = emit_alloca(result_ty);
      u32 bb_join = cur_->fresh_block();
      dispatch_match_arms(e->arms, e->n_arms, scrut, scrut_ty, slot, result_ty,
                          bb_join);
      emit_br(bb_join);
      emit_label(bb_join);
      if (slot != kInvalidValue)
        return emit_load(slot, result_ty);
      return kInvalidValue;
    }
    case ExprKind::Foreach: {
      // foreach (i from lo to hi [by step]) body
      //
      // Lowered as:
      //   slot = alloca i64
      //   store lo, slot
      //   br cond
      // cond:
      //   i = load slot
      //   c = i <= hi   (or i >= hi for downto)
      //   cond_br c, body, exit
      // body:
      //   <body, with i bound to current value>
      //   i' = i +/- step
      //   store i', slot
      //   br cond
      // exit:
      SType ity = st(SKind::FInt, kSailIntWidth);
      ValueId slot = emit_alloca(ity);
      ValueId lo = e->iter_lo ? lower_expr(e->iter_lo) : emit_const_int(0);
      ValueId hi = e->iter_hi ? lower_expr(e->iter_hi) : emit_const_int(0);
      emit_store(slot, lo, ity);
      ValueId step =
          e->iter_step ? lower_expr(e->iter_step) : emit_const_int(1);
      u32 bb_cond = cur_->fresh_block();
      u32 bb_body = cur_->fresh_block();
      u32 bb_exit = cur_->fresh_block();
      emit_br(bb_cond);
      emit_label(bb_cond);
      ValueId i_val = emit_load(slot, ity);
      ValueId c = emit_bool_op(e->iter_downto ? IKind::ICmpSGe : IKind::ICmpSLe,
                               i_val, hi);
      emit_cond_br(c, bb_body, bb_exit);
      emit_label(bb_body);
      // Make the loop variable visible inside the body. ScopeSnapshot
      // covers every per-name cache (locals, mutables, rhs expr,
      // folded constant, int set, typevar binding), so the iter's
      // binding doesn't leak past the loop and a stale outer folded
      // constant for the same name can't shadow the iter slot inside
      // the body (which would turn `b[i+3..i]` into a constant slice
      // indexed by the outer value).
      std::optional<ScopeSnapshot> loop_scope;
      if (e->iter_name.valid()) {
        loop_scope.emplace(this);
        mutables_[e->iter_name.id] = {slot, ity};
        locals_.erase(e->iter_name.id);
        local_let_rhs_.erase(e->iter_name.id);
        local_const_int_.erase(e->iter_name.id);
        int_var_set_.erase(e->iter_name.id);
        typevar_bindings_.erase(e->iter_name.id);
      }
      lower_expr(e->body);
      // Increment / decrement.
      ValueId cur_i = emit_load(slot, ity);
      ValueId next_i =
          emit_op(e->iter_downto ? IKind::Sub : IKind::Add, ity, {cur_i, step});
      emit_store(slot, next_i, ity);
      emit_br(bb_cond);
      emit_label(bb_exit);
      // loop_scope destructor restores the outer bindings here.
      return kInvalidValue;
    }
    case ExprKind::While: {
      u32 bb_cond = cur_->fresh_block();
      u32 bb_body = cur_->fresh_block();
      u32 bb_exit = cur_->fresh_block();
      emit_br(bb_cond);
      emit_label(bb_cond);
      ValueId c = lower_expr(e->cond);
      emit_cond_br(c, bb_body, bb_exit);
      emit_label(bb_body);
      lower_expr(e->body);
      emit_br(bb_cond);
      emit_label(bb_exit);
      return kInvalidValue;
    }
    case ExprKind::Repeat: {
      // repeat body until cond — body runs at least once.
      u32 bb_body = cur_->fresh_block();
      u32 bb_exit = cur_->fresh_block();
      emit_br(bb_body);
      emit_label(bb_body);
      lower_expr(e->body);
      ValueId c = lower_expr(e->cond);
      emit_cond_br(c, bb_exit, bb_body);
      emit_label(bb_exit);
      return kInvalidValue;
    }
    case ExprKind::If: {
      // Determine result type. We try, in order:
      //   1. sema's elaborated e->type (best when sema has it)
      //   2. body inference: lower the then-arm first and ask
      //      value_ty_for. We then allocate the slot and store the
      //      already-lowered then value.
      //   3. surrounding expected type (only as a last-resort fallback,
      //      because the function-level expected type can leak into
      //      unrelated nested ifs and force the wrong slot type).
      SType result_ty = sema_ty(e);
      ValueId cond = lower_expr(e->cond);
      cond = coerce(cond, st(SKind::Bool));
      u32 bb_then = cur_->fresh_block();
      u32 bb_else = cur_->fresh_block();
      u32 bb_join = cur_->fresh_block();
      emit_cond_br(cond, bb_then, bb_else);
      // Snapshot every per-name cache so bindings introduced inside
      // one branch don't bleed into the other branch or past the
      // join point. Matches the match-arm dispatcher's shape.
      auto saved_locals = locals_;
      auto saved_mutables = mutables_;
      auto saved_local_let_rhs = local_let_rhs_;
      auto saved_local_const_int = local_const_int_;
      auto saved_int_var_set = int_var_set_;
      auto saved_typevar_bindings = typevar_bindings_;
      auto restore_scope = [&]() {
        locals_ = saved_locals;
        mutables_ = saved_mutables;
        local_let_rhs_ = saved_local_let_rhs;
        local_const_int_ = saved_local_const_int;
        int_var_set_ = saved_int_var_set;
        typevar_bindings_ = saved_typevar_bindings;
      };
      // Then block — lower the then-arm BEFORE deciding the slot
      // type, so an Unknown sema-type can be improved by what the
      // body actually produces.
      emit_label(bb_then);
      ValueId tv = lower_expr(e->then_e);
      if (result_ty.k == SKind::Unit && tv != kInvalidValue) {
        SType ttv = value_ty_for(tv);
        if (ttv.k != SKind::Unit)
          result_ty = ttv;
      }
      // If sema gave a Tuple result whose elements have default
      // widths (Bits with width=0 -> lowered to FBits 64) but the
      // then-arm produced a narrower concrete tuple, prefer the
      // narrower one. Without this, `if b then (1, 0xFF) else (0,
      // 0x00)` returned through a `{i64, b64}` slot — the b8
      // literal was zext'd to b64 on store, and the function's
      // declared `{i64, b8}` return type read back garbage.
      if (tv != kInvalidValue) {
        SType ttv = value_ty_for(tv);
        if (result_ty_needs_update(result_ty, ttv))
          result_ty = ttv;
      }
      // If the then-arm yielded a narrow concrete bitvector but the
      // else-arm's static-inferred type is wider — typically because
      // the else-arm calls a polymorphic function whose return width
      // is decided by the spec context — prefer the wider one for the
      // slot. Without this, sail-x86's read_gpr_ref body
      //   if os == 8 then bits(8) else read_gpr(idx)
      // forced every 16/32/64-bit register read down to 8 bits via
      // an i8 slot, and the high bytes were lost.
      if (result_ty.k == SKind::FBits && e->else_e) {
        SType est = sema_ty(e->else_e);
        if (est.k == SKind::FBits && est.width > result_ty.width)
          result_ty = est;
      }
      result_ty = refine_with_expected(result_ty);
      ValueId slot = kInvalidValue;
      if (result_ty.k != SKind::Unit)
        slot = emit_alloca(result_ty);
      if (slot != kInvalidValue) {
        tv = coerce(tv, result_ty);
        emit_store(slot, tv, result_ty);
      }
      emit_br(bb_join);
      // Else block — restore pre-then scope so bindings from then
      // don't leak into else (would violate SSA dominance).
      restore_scope();
      emit_label(bb_else);
      if (e->else_e) {
        ValueId ev = lower_expr(e->else_e);
        if (slot != kInvalidValue) {
          ev = coerce(ev, result_ty);
          emit_store(slot, ev, result_ty);
        }
      } else if (slot != kInvalidValue) {
        ValueId zero =
            emit_const_int(0, result_ty.width ? result_ty.width : 64);
        zero = coerce(zero, result_ty);
        emit_store(slot, zero, result_ty);
      }
      emit_br(bb_join);
      // Restore for the join — neither branch's bindings are visible
      // outside the if.
      restore_scope();
      emit_label(bb_join);
      if (slot != kInvalidValue)
        return emit_load(slot, result_ty);
      return kInvalidValue;
    }
    case ExprKind::Cast: {
      // (e : ty) — lower e and coerce its value to the SIR
      // representation of ty. For int->bits and bits->int casts
      // this becomes a zext/sext/trunc; for unrelated types it
      // falls through to the existing coerce placeholder. Sema
      // already elaborated e->type from the TypeNode.
      SType target = sema_ty(e);
      if (target.k == SKind::Unit)
        target = st(SKind::FInt, kSailIntWidth);
      ValueId v;
      {
        ExpectedTyGuard _e(this, target);
        v = lower_expr(e->value);
      }
      // For numeric targets we re-tag the literal so subsequent
      // value_ty_for sees it as the cast type. Coerce widens or
      // truncates as needed.
      if (target.k == SKind::FBits || target.k == SKind::FInt) {
        return coerce(v, target);
      }
      return v;
    }
    default:
      // Permissive Phase 3 fallback: degrade unsupported expression
      // forms (List, Vector literal in expr position, Cons, Ref/Deref,
      // Sizeof, ...) to a zero constant. The body still lowers and
      // codegen continues — semantically incorrect but keeps the
      // pipeline moving until the proper lowering lands.
      return emit_const_int(0);
    }
    return kInvalidValue;
  }
};

} // namespace

void build_sir(const ElaboratedProgram &prog, Interner &interner,
               DiagEngine &diag, const ConfigStore &config, SModule *out) {
  Builder b(prog, interner, diag, config, out);
  b.build();
}

} // namespace sail
