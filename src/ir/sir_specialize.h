#ifndef SAIL_IR_SIR_SPECIALIZE_H
#define SAIL_IR_SIR_SPECIALIZE_H

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ir/sir.h"
#include "sema/type_check.h"
#include "support/intern.h"
#include "support/types.h"

namespace sail {

struct FunDef;

// Monomorphisation cache for the SIR builder.
//
// Sail functions can be polymorphic (`forall 'n. bits('n) -> ...`) and the
// SIR builder produces one specialisation per concrete arg-type tuple. The
// cache de-duplicates specs by a structural key over (function name, param
// types, optional return suffix), tracks the wrapped return type for
// may-throw functions, and queues new specs to be lowered later.
//
// The cache deliberately does NOT know how to lower a function body —
// `drain()` calls back into a body builder supplied by the SIR builder.
// That keeps `lower_expr` and the call-graph walk responsible for SSA
// construction while the cache handles bookkeeping.
class SpecializationCache {
public:
  SpecializationCache(const ElaboratedProgram &prog, Interner &interner,
                      SModule *out_module);

  // Lower a semantic type, interning concrete option layouts in the
  // same module as function specializations.
  SType lower_type(const Type *t);
  SType option_type(SType payload);
  u32 option_id() const { return option_id_; }
  bool is_option(SType t) const {
    return t.k == SKind::Union &&
           (t.struct_name_id == option_id_ ||
            option_instances_.contains(t.struct_name_id));
  }
  const auto &option_instances() const { return option_instances_; }

  // True iff `fd`'s declared signature has no typevars or unresolved bits
  // widths. Used by the SIR builder's initial pass to seed monomorphic
  // roots from `prog_.functions`.
  bool signature_is_concrete(FunDef *fd) const;

  // Initial-pass enqueue: schedule the default spec for a monomorphic-root
  // function (one for which `signature_is_concrete` returned true). The
  // params come from the declared signature, lowered through
  // `lower_type`; Unit params are skipped to keep the LLVM ABI free
  // of `void` parameters. When the declared return type is Unknown the
  // signature lowers it to Unit by default — callers that have already
  // inferred a real return type from the function body can pass it via
  // `ret_override` to overwrite the default. Pass Unit (the kind) to
  // mean "no override".
  void enqueue_from_signature(FunDef *fd, SType ret_override = {});

  // Compute the structural key used for deduplication. Same key => same
  // specialisation. The optional `suffix` is appended verbatim, used by
  // call sites that pre-suffix the mangled name with `$RN` / `$RT...` so
  // distinct literal-return shapes get distinct cache slots.
  std::string spec_key(u32 name_id, const std::vector<SType> &params,
                       std::string_view suffix = {}) const;

  // Compute the mangled symbol name for a (base, param-types) pair.
  std::string mangle(std::string_view base,
                     const std::vector<SType> &params) const;

  // Append a single SType's mangle to `s`. Used by call sites that build
  // a `$RT...` literal-tuple-return suffix on the fly.
  void append_mangle(std::string &s, const SType &p) const;

  // Look up a previously-cached spec by key. Returns false on miss.
  // On hit, writes the mangled name to *out_mangled and the (possibly
  // may-throw-wrapped) return type to *out_ret_ty.
  bool find(const std::string &key, std::string *out_mangled,
            SType *out_ret_ty) const;

  // Insert a new spec into the cache and worklist. The supplied `ret`
  // is the unwrapped return type; for may-throw functions the cache
  // wraps it to `{T, payload, status}` and returns the wrapped form.
  // The caller should use the returned SType for the Call instruction.
  SType add(FunDef *fd, std::vector<SType> params, SType ret,
            std::string mangled, const std::string &key,
            std::vector<std::pair<u32, i64>> const_args = {},
            std::vector<std::pair<u32, i64>> typevar_bindings = {});

  // Drain the worklist by calling `build_one(fd, params, ret, mangled)`
  // for each pending spec. The body builder is responsible for the
  // actual SIR lowering of the function body.
  using BodyBuilder = std::function<void(
      FunDef *, const std::vector<SType> &, SType, const std::string &,
      const std::vector<std::pair<u32, i64>> &,
      const std::vector<std::pair<u32, i64>> &)>;
  void drain(BodyBuilder build_one);

  // Update the recorded return type for a mangled spec. Used by
  // build_specialization after body inference improves the return type
  // beyond the initial guess.
  void set_return_ty(const std::string &mangled, SType ret_ty);

private:
  const ElaboratedProgram &prog_;
  Interner &interner_;
  SModule *out_module_;
  u32 option_id_;
  std::unordered_set<u32> option_instances_;
  std::unordered_map<u32, const Type *> globals_;
  std::unordered_set<u32> may_throw_funcs_;

  // Spec key (`spec_key()` output) -> mangled callee name.
  std::unordered_map<std::string, std::string> spec_cache_;

  // Per-function count of specialisations cached so far. Used to cap
  // runaway spec creation — see the comment in `add`.
  std::unordered_map<u32, u32> specs_per_fn_;

  // Mangled name -> spec's (possibly may-throw-wrapped) return type.
  std::unordered_map<std::string, SType> spec_return_ty_;

  // Worklist of specs that have been enqueued but not yet built.
  struct PendingSpec {
    FunDef *fd;
    std::vector<SType> params;
    SType ret;
    std::string mangled;
    // Constant integer values for explicit params. When the call site
    // passes a compile-time-constant arg (literal or case-split-bound
    // variable), the (arg_index, value) pair is recorded here. The
    // body builder uses these to populate local_const_int_ so the
    // function body can case-split on the parameter's value.
    std::vector<std::pair<u32, i64>> const_args;
    // Typevar bindings resolved at the call site (typevar name_id ->
    // concrete value). Used to pre-seed typevar_bindings_ in the body
    // builder so `bits('n)` annotations in the body fold to concrete
    // widths. Replaces the earlier $T-suffix-parsing round trip.
    std::vector<std::pair<u32, i64>> typevar_bindings;
  };
  std::vector<PendingSpec> spec_worklist_;

  void append_type_key(std::string &s, const SType &p) const;
};

} // namespace sail

#endif
