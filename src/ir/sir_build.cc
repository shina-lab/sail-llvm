// Phase 3 SIR builder.
//
// Walks the elaborated AST and produces SIR. Supports the subset needed
// for arithmetic, control flow, and function calls between user-defined
// Sail functions. Pattern matching, polymorphism, exceptions, and
// bitvector operations beyond fixed widths come later.

#include "ir/sir_build.h"

#include <cstring>
#include <format>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace sail {

namespace {

// Convert a sema Type to an SType. Tuple types need access to the
// SModule's pool to allocate stable element-array storage.
SType lower_type_into(SModule *out, const Type *t) {
  if (!t)
    return st(SKind::Unit);
  switch (t->kind) {
  case TypeKind::Unit:
    return st(SKind::Unit);
  case TypeKind::Bool:
    return st(SKind::Bool);
  case TypeKind::Int:
    return st(SKind::FInt, 64);
  case TypeKind::String:
    return st(SKind::Str);
  case TypeKind::Bits:
    return st(SKind::FBits, u32(t->width ? t->width : 64));
  case TypeKind::Tuple: {
    std::vector<SType> elems;
    for (u32 i = 0; i < t->n_children; i++)
      elems.push_back(lower_type_into(out, t->children[i]));
    SType st_t = out->make_tuple_ty(std::move(elems));
    st_t.struct_name_id = t->struct_name_id;
    return st_t;
  }
  case TypeKind::Vector: {
    SType s;
    s.k = SKind::Vector;
    s.width = u32(t->width);
    if (t->n_children > 0 && t->children[0]) {
      std::vector<SType> elems;
      elems.push_back(lower_type_into(out, t->children[0]));
      SType helper = out->make_tuple_ty(std::move(elems));
      s.elems = helper.elems;
      s.n_elems = 1;
    }
    return s;
  }
  case TypeKind::Union: {
    // Builder owns the variant-info registration; here we just stamp
    // the union name id and let value_ty_for sites pick it up. The
    // registry is populated lazily by Builder::ensure_union_info().
    return out->make_union_ty(t->struct_name_id);
  }
  case TypeKind::List: {
    // The element type isn't tracked in SIR — every list is an
    // opaque pointer to a runtime cons-cell chain whose head is i64.
    SType s;
    s.k = SKind::List;
    return s;
  }
  default:
    return st(SKind::Unit);
  }
}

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

bool is_known_arith_op(const std::string &name) {
  for (const auto &e : kArithOps)
    if (e.name == name)
      return true;
  return false;
}
bool is_known_cmp_op(const std::string &name) {
  for (const auto &e : kCmpOps)
    if (e.name == name)
      return true;
  return false;
}
IKind arith_op_kind(const std::string &name) {
  for (const auto &e : kArithOps)
    if (e.name == name)
      return e.k;
  return IKind::Add; // unreachable: caller guards with is_known_arith_op.
}
IKind cmp_op_kind(const std::string &name) {
  for (const auto &e : kCmpOps)
    if (e.name == name)
      return e.k;
  return IKind::ICmpEq; // unreachable: caller guards with is_known_cmp_op.
}

class Builder {
public:
  Builder(const ElaboratedProgram &prog, Interner &interner, DiagEngine &diag,
          SModule *out)
      : prog_(prog), interner_(interner), diag_(diag), out_(out) {}

  void build() {
    // Externs the runtime always provides.
    add_extern("sail_print_endline", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_prerr_endline", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_print", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_prerr", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_print_int", st(SKind::Unit), {st(SKind::FInt, 64)});
    add_extern("sail_print_bits", st(SKind::Unit),
               {st(SKind::FInt, 64), st(SKind::FInt, 32)});
    // (No exception runtime: throws and catches are pure SIR control
    // flow with the payload carried in the return tuple alongside
    // the status field. See compute_may_throw / enqueue_spec.)
    add_extern("sail_string_concat", st(SKind::Str),
               {st(SKind::Str), st(SKind::Str)});
    add_extern("sail_dec_str", st(SKind::Str), {st(SKind::FInt, 64)});
    add_extern("sail_hex_str", st(SKind::Str), {st(SKind::FInt, 64)});
    add_extern("sail_string_eq", st(SKind::FInt, 32),
               {st(SKind::Str), st(SKind::Str)});
    add_extern("sail_string_of_bits", st(SKind::Str),
               {st(SKind::FInt, 64), st(SKind::FInt, 32)});
    // list(int) helpers — see runtime/sail_llvm_rt for the C side.
    // Lists are represented as opaque pointers (SKind::List).
    add_extern("sail_list_nil", st(SKind::List), {});
    add_extern("sail_list_cons", st(SKind::List),
               {st(SKind::FInt, 64), st(SKind::List)});
    add_extern("sail_list_head", st(SKind::FInt, 64), {st(SKind::List)});
    add_extern("sail_list_tail", st(SKind::List), {st(SKind::List)});
    add_extern("sail_list_is_empty", st(SKind::Bool), {st(SKind::List)});
    add_extern("sail_list_length", st(SKind::FInt, 64), {st(SKind::List)});

    // Numeric helpers provided by the runtime. They have plain int
    // ABIs but Sail's val specs declare them with polymorphic
    // shapes (e.g. `to_bits_truncate` has `bits('l)` return). Pre-
    // declare them with the runtime ABI so call sites whose own
    // body inference can't see through the polymorphism don't
    // default the call's return type to Unit and end up emitting
    // `call void` for what should be a value-returning helper.
    add_extern("get_slice_int", st(SKind::FInt, 64),
               {st(SKind::FInt, 64), st(SKind::FInt, 64), st(SKind::FInt, 64)});
    add_extern("negate", st(SKind::FInt, 64), {st(SKind::FInt, 64)});
    add_extern("pow2", st(SKind::FInt, 64), {st(SKind::FInt, 64)});
    add_extern("quot_round_zero", st(SKind::FInt, 64),
               {st(SKind::FInt, 64), st(SKind::FInt, 64)});
    add_extern("rem_round_zero", st(SKind::FInt, 64),
               {st(SKind::FInt, 64), st(SKind::FInt, 64)});
    add_extern("sail_zeros", st(SKind::FInt, 64), {st(SKind::FInt, 64)});
    add_extern("sail_ones", st(SKind::FInt, 64), {st(SKind::FInt, 64)});

    // Pre-populate the per-variant payload registry for every declared
    // union. Done here so that any downstream lowering (parameter
    // types, register types, codegen) can look up variant payload
    // STypes by union name id without re-walking the sema layer.
    for (const auto &kv : prog_.unions) {
      const UnionInfo &ui = kv.second;
      auto &slot = out_->union_info[kv.first];
      slot.clear();
      slot.reserve(ui.variants.size());
      for (const UnionVariantInfo &v : ui.variants) {
        std::vector<SType> payload;
        payload.reserve(v.payload_types.size());
        for (const Type *pt : v.payload_types) {
          payload.push_back(lower_type_into(out_, pt));
        }
        slot.push_back(std::move(payload));
      }
    }

    // Build a name -> FunDef map so Call lowering can find callees
    // without iterating prog_.functions linearly.
    for (FunDef *fd : prog_.functions)
      funcs_by_name_[fd->name.id] = fd;

    // Determine which user functions may let an exception escape.
    // Done before any specialization is queued so that enqueue_spec()
    // can wrap each may-throw function's return type in {T, i64}.
    compute_may_throw();

    // Emit a global per register.
    for (const auto &kv : prog_.registers) {
      SModule::Register r;
      // We don't have the original Symbol — fish it out of locals_ via
      // the interner reverse map. We just store the id-based key in r.name
      // by creating a Symbol from the id.
      r.name = Symbol{kv.first};
      r.ty = lower_type_into(out_, kv.second);
      out_->registers.push_back(r);
    }

    // Find every monomorphic root: any function whose declared
    // signature has fully concrete parameter types. These are the
    // entry points; everything else is reached on-demand from their
    // bodies via Call lowering's specialization cache.
    for (FunDef *fd : prog_.functions) {
      if (signature_is_concrete(fd))
        enqueue_spec_from_signature(fd);
    }
    drain_worklist();
    // If any register declared an initializer, emit a
    // `sail_register_init` function that performs the stores. The
    // C runtime calls this before sail_main(), and a weak no-op
    // definition exists in rt_main.c so it links even if the SIR
    // builder doesn't emit one.
    if (!prog_.register_init.empty())
      emit_register_init();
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
    cur_in_overload_id_ = 0;
    for (const auto &kv : prog_.register_init) {
      u32 reg_id = kv.first;
      Expr *init = kv.second;
      auto rty_it = prog_.registers.find(reg_id);
      if (rty_it == prog_.registers.end())
        continue;
      SType rty = lower_type_into(out_, rty_it->second);
      if (rty.k == SKind::Unit)
        rty = st(SKind::FInt, 64);
      expected_ty_stack_.push_back(rty);
      ValueId v = lower_expr(init);
      expected_ty_stack_.pop_back();
      v = coerce(v, rty);
      emit_reg_store(reg_id, rty, v);
    }
    emit_void(IKind::Ret, st(SKind::Unit), {});
  }

  // A signature is "concrete" if every parameter and the return type
  // lower to non-Unknown SIR types. Functions with type-variable
  // parameters (`forall 'n. bits('n) -> ...`) won't qualify and so
  // only get built when called with specific arg types from a
  // monomorphic root.
  //
  // Sail's `unit -> X` and `() -> X` are equivalent: the val spec lists
  // unit as a param while the function definition uses an empty
  // parameter list. We tolerate that mismatch.
  bool signature_is_concrete(FunDef *fd) {
    auto it = prog_.globals.find(fd->name.id);
    if (it == prog_.globals.end() || !it->second ||
        it->second->kind != TypeKind::Fn) {
      return false;
    }
    const Type *fnt = it->second;
    for (u32 i = 0; i < fnt->n_children; i++) {
      if (!fnt->children[i] || fnt->children[i]->kind == TypeKind::Unknown)
        return false;
    }
    // Return type may be Unknown — we can default it to Unit and let
    // body inference fix it later. Only the parameters need to be
    // concrete to consider this a monomorphic root.
    return true;
  }

private:
  const ElaboratedProgram &prog_;
  Interner &interner_;
  DiagEngine &diag_;
  SModule *out_;

  SFunction *cur_ = nullptr;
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

  // Monomorphisation: name id -> FunDef* (for callee lookup).
  std::unordered_map<u32, FunDef *> funcs_by_name_;
  // Set of FunDef name ids whose body can let an exception escape.
  // Computed by compute_may_throw() before we lower any specialization.
  // Functions in this set get their return type rewritten from `T` to
  // `{T, payload, status}` (status: 0=ok, 1=threw; payload is the
  // value passed to `throw`); each call site to such a function gets
  // an inline status check + branch that either propagates the error
  // tuple back or hands the payload to the nearest enclosing catch.
  std::unordered_set<u32> may_throw_funcs_;
  // The original (user-declared) return type of the function being
  // lowered. While inside a may-throw function this is the unwrapped
  // T, not the wrapped {T, payload, status} tuple — used by `throw`
  // and call-site error checks to build the error-return tuple.
  SType cur_user_ret_ty_{};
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
  // Specialization cache: spec key -> mangled callee name.
  std::unordered_map<std::string, std::string> spec_cache_;
  // Worklist of (FunDef*, param types, mangled name) waiting to build.
  struct PendingSpec {
    FunDef *fd;
    std::vector<SType> params;
    SType ret;
    std::string mangled;
  };
  std::vector<PendingSpec> spec_worklist_;

  // Recursively encode an SType so two structurally distinct types
  // never share a key (and so two identical types always do).
  void append_type_key(std::string &s, const SType &p) {
    s += std::format("{}:{}", int(p.k), p.width);
    if (p.k == SKind::Tuple) {
      s += std::format(":{}[", p.struct_name_id);
      for (u32 i = 0; i < p.n_elems; i++) {
        if (i)
          s += ",";
        append_type_key(s, p.elems[i]);
      }
      s += "]";
    } else if (p.k == SKind::Vector) {
      s += "<";
      if (p.n_elems > 0 && p.elems)
        append_type_key(s, p.elems[0]);
      s += ">";
    } else if (p.k == SKind::Union) {
      // The union name id is the only structural disambiguator we
      // need: variants and their payloads come from the SModule
      // registry, and a single union name maps to exactly one layout.
      s += std::format("U{}", p.struct_name_id);
    }
  }

  // Compute a stable string key from a function name + parameter types.
  // Same key => same specialization.
  std::string spec_key(u32 name_id, const std::vector<SType> &params) {
    std::string s = std::to_string(name_id);
    for (const SType &p : params) {
      s += "|";
      append_type_key(s, p);
    }
    return s;
  }

  void append_mangle(std::string &s, const SType &p) {
    switch (p.k) {
    case SKind::Unit:
      s += "u";
      break;
    case SKind::Bool:
      s += "b";
      break;
    case SKind::FInt:
      s += std::format("i{}", p.width);
      break;
    case SKind::FBits:
      s += std::format("B{}", p.width);
      break;
    case SKind::Str:
      s += "s";
      break;
    case SKind::Vector:
      s += std::format("V{}x", p.width);
      if (p.n_elems > 0 && p.elems)
        append_mangle(s, p.elems[0]);
      else
        s += "u";
      break;
    case SKind::Tuple:
      s += "T";
      if (p.struct_name_id)
        s += std::format("n{}", p.struct_name_id);
      s += std::to_string(p.n_elems);
      // Recursively encode element types so two structurally distinct
      // anonymous tuples with the same arity don't collide.
      if (p.n_elems > 0 && p.n_elems <= 4) {
        // For small tuples include each element; for larger structs
        // the struct_name_id already disambiguates.
        s += "$";
        for (u32 i = 0; i < p.n_elems; i++) {
          append_mangle(s, p.elems[i]);
          s += "_";
        }
        if (s.back() == '_')
          s.pop_back();
      }
      break;
    case SKind::Union:
      s += std::format("U{}", p.struct_name_id);
      break;
    case SKind::List:
      s += "L";
      break;
    }
  }

  std::string mangle_spec(std::string_view base,
                          const std::vector<SType> &params) {
    std::string s(base);
    if (params.empty())
      return s;
    s += "$";
    for (const SType &p : params) {
      append_mangle(s, p);
      s += "_";
    }
    if (!s.empty() && s.back() == '_')
      s.pop_back();
    return s;
  }

  // ---------- may-throw inference (AST level) ----------
  //
  // Walk every FunDef body and decide whether the function can let an
  // exception escape upward to its caller. A function may throw if its
  // body contains a `throw` expression OR a call to a may-throw user
  // function, EXCLUDING any sub-expression enclosed by a `try` whose
  // first catch arm is a wildcard pattern (a wildcard fully consumes
  // the throw effect). Selective catches are conservatively treated
  // as not consuming.
  //
  // We collect, for each function, (1) whether the body has a direct
  // visible throw and (2) the set of user-function names called from
  // visible positions, then propagate may-throw to fixpoint over the
  // call graph.
  void walk_throws_collect(Expr *e, bool &direct,
                           std::unordered_set<u32> &calls) {
    if (!e)
      return;
    switch (e->kind) {
    case ExprKind::Throw:
      direct = true;
      walk_throws_collect(e->value, direct, calls);
      return;
    case ExprKind::Try: {
      // A wildcard first arm consumes any throw escaping the body.
      bool consumes = (e->n_arms > 0 && e->arms[0].pat &&
                       e->arms[0].pat->kind == PatKind::Wildcard);
      if (!consumes)
        walk_throws_collect(e->body, direct, calls);
      // Catch arms themselves can re-throw or call may-throw fns;
      // those escapes do leave the surrounding Try.
      for (u32 i = 0; i < e->n_arms; i++) {
        walk_throws_collect(e->arms[i].guard, direct, calls);
        walk_throws_collect(e->arms[i].body, direct, calls);
      }
      return;
    }
    case ExprKind::Call:
      if (e->name.valid())
        calls.insert(e->name.id);
      // Fall through to walk arguments below.
      break;
    default:
      break;
    }
    for (u32 i = 0; i < e->n_children; i++)
      walk_throws_collect(e->children[i], direct, calls);
    walk_throws_collect(e->cond, direct, calls);
    walk_throws_collect(e->then_e, direct, calls);
    walk_throws_collect(e->else_e, direct, calls);
    walk_throws_collect(e->value, direct, calls);
    walk_throws_collect(e->body, direct, calls);
    for (u32 i = 0; i < e->n_arms; i++) {
      walk_throws_collect(e->arms[i].guard, direct, calls);
      walk_throws_collect(e->arms[i].body, direct, calls);
    }
    for (u32 i = 0; i < e->n_fields; i++)
      walk_throws_collect(e->fields[i].value, direct, calls);
    walk_throws_collect(e->idx_lo, direct, calls);
    walk_throws_collect(e->idx_hi, direct, calls);
    walk_throws_collect(e->iter_lo, direct, calls);
    walk_throws_collect(e->iter_hi, direct, calls);
    walk_throws_collect(e->iter_step, direct, calls);
  }

  void compute_may_throw() {
    struct Info {
      bool direct = false;
      std::unordered_set<u32> calls;
    };
    std::unordered_map<u32, Info> info;
    info.reserve(prog_.functions.size());
    for (FunDef *fd : prog_.functions) {
      Info &i = info[fd->name.id];
      walk_throws_collect(fd->body, i.direct, i.calls);
      if (i.direct)
        may_throw_funcs_.insert(fd->name.id);
    }
    bool changed = true;
    while (changed) {
      changed = false;
      for (const auto &kv : info) {
        if (may_throw_funcs_.count(kv.first))
          continue;
        for (u32 callee : kv.second.calls) {
          if (may_throw_funcs_.count(callee)) {
            may_throw_funcs_.insert(kv.first);
            changed = true;
            break;
          }
        }
      }
    }
  }

  // Schedule a specialization for the given function with the
  // declared-signature parameter types. Used for the initial pass over
  // prog_.functions and for any function that's a "natural" entry point.
  void enqueue_spec_from_signature(FunDef *fd) {
    std::vector<SType> params;
    SType ret = st(SKind::Unit);
    auto it = prog_.globals.find(fd->name.id);
    if (it != prog_.globals.end() && it->second &&
        it->second->kind == TypeKind::Fn) {
      const Type *fnt = it->second;
      for (u32 i = 0; i < fnt->n_children; i++) {
        SType pty = lower_type_into(out_, fnt->children[i]);
        if (pty.k == SKind::Unit)
          continue;
        params.push_back(pty);
      }
      ret = lower_type_into(out_, fnt->result);
    }
    // Sail represents `(A, B) -> C` as `Fn{Tuple{A,B}}` — i.e. one
    // tuple parameter — but the function definition has two source
    // params. Unwrap the tuple to match the call-site shape so the
    // generated default spec has the same number of LLVM parameters
    // as call-driven specs (and so call-site specs hit the cache).
    // Skip the unwrap when params[0] is a *named struct* (has
    // struct_name_id) — that's a real one-arg function whose single
    // param happens to be a struct, not the Sail tuple wrapper.
    if (params.size() == 1 && params[0].k == SKind::Tuple &&
        params[0].struct_name_id == 0 && params[0].n_elems == fd->n_params) {
      SType outer = params[0];
      params.clear();
      for (u32 i = 0; i < outer.n_elems; i++) {
        SType e = outer.elems[i];
        // Promote Unit elements to i64 placeholders so the LLVM
        // function signature has no `void` parameters.
        if (e.k == SKind::Unit)
          e = st(SKind::FInt, 64);
        params.push_back(e);
      }
    }
    std::string base(interner_.str(fd->name));
    std::string mangled = base;
    enqueue_spec(fd, params, ret, mangled);
  }

  // Schedule (or look up) a specialization. Returns the mangled name.
  // For may-throw functions the declared return type T is wrapped to
  // {T, payload, status} so the optimizer sees the entire exception
  // path in pure SIR. status: 0=ok / 1=threw; payload: i64 carrying
  // the value passed to `throw` (i64 because the only payload type
  // we currently support in source is `int`; once exception unions
  // are declared this will become the union's SType).
  std::string enqueue_spec(FunDef *fd, std::vector<SType> params, SType ret,
                           std::string mangled) {
    if (may_throw_funcs_.count(fd->name.id)) {
      SType value_ty = ret;
      if (value_ty.k == SKind::Unit)
        value_ty = st(SKind::FInt, 64);
      ret = out_->make_tuple_ty({value_ty, st(SKind::FInt, 64), // payload
                                 st(SKind::FInt, 64)});         // status
    }
    // The cache key has to include the mangled name, so callers
    // that pre-suffix the mangled name (e.g. with `$RN` for
    // literal-arg-derived return widths) get distinct cache slots
    // and each gets its body actually built. Without this the
    // first caller's spec wins and later callers reference an
    // undefined symbol at link time.
    std::string key = spec_key(fd->name.id, params) + "|" + mangled;
    auto it = spec_cache_.find(key);
    if (it != spec_cache_.end())
      return it->second;
    spec_cache_[key] = mangled;
    spec_return_ty_[mangled] = ret;
    spec_worklist_.push_back({fd, std::move(params), ret, mangled});
    return mangled;
  }

  std::unordered_map<std::string, SType> spec_return_ty_;

  // Walk a function body and try to determine its result type without
  // actually lowering anything. Used so the Call instruction at the
  // caller can carry the right return type even when the callee has
  // a declared signature of Unknown.
  SType infer_body_return_type(Expr *body, const std::vector<SType> &params,
                               FunDef *fd, int depth = 0) {
    if (!body || depth > 6)
      return st(SKind::Unit);
    switch (body->kind) {
    case ExprKind::IntLit:
      return st(SKind::FInt, 64);
    case ExprKind::BoolLit:
      return st(SKind::Bool);
    case ExprKind::StringLit:
      return st(SKind::Str);
    case ExprKind::UnitLit:
      return st(SKind::Unit);
    case ExprKind::BitsLit:
      return st(SKind::FBits, 0);
    case ExprKind::Var: {
      // Look up the parameter index by name.
      for (u32 i = 0; i < fd->n_params && i < params.size(); i++) {
        if (fd->params[i]->name == body->name)
          return params[i];
      }
      // Register read.
      auto rit = prog_.registers.find(body->name.id);
      if (rit != prog_.registers.end())
        return lower_type_into(out_, rit->second);
      return st(SKind::Unit);
    }
    case ExprKind::Block: {
      if (body->n_children == 0)
        return st(SKind::Unit);
      return infer_body_return_type(body->children[body->n_children - 1],
                                    params, fd, depth + 1);
    }
    case ExprKind::If: {
      SType t = infer_body_return_type(body->then_e, params, fd, depth + 1);
      if (t.k != SKind::Unit)
        return t;
      return infer_body_return_type(body->else_e, params, fd, depth + 1);
    }
    case ExprKind::Let:
      return infer_body_return_type(body->body, params, fd, depth + 1);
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
      SType widest = st(SKind::Unit);
      for (u32 i = 0; i < body->n_arms; i++) {
        SType t =
            infer_body_return_type(body->arms[i].body, params, fd, depth + 1);
        if (t.k == SKind::Unit)
          continue;
        if (widest.k == SKind::Unit) {
          widest = t;
        } else if (t.k == widest.k && t.width > widest.width) {
          widest = t;
        }
      }
      return widest;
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
      if (base.k == SKind::Vector && base.elems && base.n_elems > 0) {
        return base.elems[0];
      }
      return st(SKind::Unit);
    }
    case ExprKind::Call: {
      // Built-in arithmetic or comparison: result type matches the
      // first arg's type (which may itself be a parameter).
      std::string n(interner_.str(body->name));
      if (is_known_arith_op(n) && body->n_children == 2) {
        SType ta =
            infer_body_return_type(body->children[0], params, fd, depth + 1);
        if (ta.k != SKind::Unit)
          return ta;
      }
      if (is_known_cmp_op(n))
        return st(SKind::Bool);
      // Look up declared return type.
      auto git = prog_.globals.find(body->name.id);
      if (git != prog_.globals.end() && git->second &&
          git->second->kind == TypeKind::Fn) {
        return lower_type_into(out_, git->second->result);
      }
      // Overload set: walk every alternative and return the first
      // alt with a non-Unit declared return. Without this,
      // \`function read_memref_val(os, m) = read_mem(m)\` would
      // body-infer to Unit (because \`read_mem\` is the overload
      // set name with no global Type), the spec would emit
      // \`define void @read_memref_val\`, and every caller's value
      // would be lost — exec_movs's \`v(dst) = v(os, src)\` then
      // wrote \`i64 0\` to memory instead of the loaded value.
      auto oit = prog_.overloads.find(body->name.id);
      if (oit != prog_.overloads.end()) {
        for (u32 alt_id : oit->second) {
          auto fit = prog_.globals.find(alt_id);
          if (fit == prog_.globals.end() || !fit->second ||
              fit->second->kind != TypeKind::Fn || !fit->second->result)
            continue;
          SType t = lower_type_into(out_, fit->second->result);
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

  // Lightweight type inference for an expression, used by Match
  // result-type determination so we can pre-allocate the merge slot
  // without committing to a specific arm body. Doesn't emit IR.
  SType infer_expr_type(Expr *e) {
    if (!e)
      return st(SKind::Unit);
    switch (e->kind) {
    case ExprKind::IntLit:
      return st(SKind::FInt, 64);
    case ExprKind::BoolLit:
      return st(SKind::Bool);
    case ExprKind::StringLit:
      return st(SKind::Str);
    case ExprKind::UnitLit:
      return st(SKind::Unit);
    case ExprKind::BitsLit:
      return st(SKind::FBits, 0);
    case ExprKind::Var: {
      // Could be a local, register, or global. Best-effort lookup.
      auto lit = locals_.find(e->name.id);
      if (lit != locals_.end())
        return value_ty_for(lit->second);
      auto rit = prog_.registers.find(e->name.id);
      if (rit != prog_.registers.end())
        return lower_type_into(out_, rit->second);
      return st(SKind::Unit);
    }
    case ExprKind::Block:
      if (e->n_children > 0)
        return infer_expr_type(e->children[e->n_children - 1]);
      return st(SKind::Unit);
    case ExprKind::Let:
      return infer_expr_type(e->body);
    case ExprKind::If: {
      SType t = infer_expr_type(e->then_e);
      if (t.k != SKind::Unit)
        return t;
      return infer_expr_type(e->else_e);
    }
    case ExprKind::Match: {
      for (u32 i = 0; i < e->n_arms; i++) {
        SType t = infer_expr_type(e->arms[i].body);
        if (t.k != SKind::Unit)
          return t;
      }
      return st(SKind::Unit);
    }
    case ExprKind::Call: {
      std::string n(interner_.str(e->name));
      if (is_known_arith_op(n) && e->n_children >= 1) {
        return infer_expr_type(e->children[0]);
      }
      if (is_known_cmp_op(n))
        return st(SKind::Bool);
      // User function: peek at the declared return type if it's
      // concrete.
      auto git = prog_.globals.find(e->name.id);
      if (git != prog_.globals.end() && git->second &&
          git->second->kind == TypeKind::Fn) {
        return lower_type_into(out_, git->second->result);
      }
      return st(SKind::Unit);
    }
    case ExprKind::Field: {
      // Try to walk the receiver type and look up the field.
      SType rt = infer_expr_type(e->value);
      if (rt.k == SKind::Tuple && rt.struct_name_id != 0) {
        auto sit = prog_.structs.find(rt.struct_name_id);
        if (sit != prog_.structs.end()) {
          auto fi = sit->second.field_index.find(e->name.id);
          if (fi != sit->second.field_index.end() && fi->second < rt.n_elems) {
            return rt.elems[fi->second];
          }
        }
      }
      // Bitfield field: produce a slice-width FBits.
      auto bf = prog_.bitfield_field.find(e->name.id);
      if (bf != prog_.bitfield_field.end()) {
        i32 hi, lo;
        u32 total_w;
        std::tie(hi, lo, total_w) = bf->second;
        return st(SKind::FBits, u32(hi - lo + 1));
      }
      return st(SKind::Unit);
    }
    case ExprKind::Cast:
      if (e->type)
        return lower_type_into(out_, static_cast<Type *>(e->type));
      return st(SKind::Unit);
    case ExprKind::StructLit:
    case ExprKind::StructUpdate:
      if (e->type)
        return lower_type_into(out_, static_cast<Type *>(e->type));
      return st(SKind::Unit);
    case ExprKind::Tuple: {
      // Infer the tuple's element types from the children. Used by
      // Match result-type determination so a match arm body that
      // returns a tuple expression `(x, y)` produces the right
      // SIR Tuple shape instead of falling through to the
      // declared (possibly polymorphic-default) type.
      std::vector<SType> elems;
      for (u32 i = 0; i < e->n_children; i++) {
        elems.push_back(infer_expr_type(e->children[i]));
      }
      if (elems.empty())
        return st(SKind::Unit);
      return out_->make_tuple_ty(std::move(elems));
    }
    default:
      return st(SKind::Unit);
    }
  }

  void drain_worklist() {
    while (!spec_worklist_.empty()) {
      PendingSpec ps = std::move(spec_worklist_.back());
      spec_worklist_.pop_back();
      build_specialization(ps.fd, ps.params, ps.ret, ps.mangled);
    }
  }

  void build_specialization(FunDef *fd, const std::vector<SType> &params,
                            SType ret, const std::string &mangled) {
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
    {
      auto git = prog_.globals.find(fd->name.id);
      if (git != prog_.globals.end() && git->second &&
          git->second->kind == TypeKind::Fn) {
        const Type *fnt = git->second;
        if (cur_->param_tys.size() == fnt->n_children) {
          for (u32 i = 0; i < fnt->n_children; i++) {
            SType decl = lower_type_into(out_, fnt->children[i]);
            if (decl.k == SKind::Tuple && decl.struct_name_id != 0 &&
                cur_->param_tys[i].k == SKind::Tuple &&
                cur_->param_tys[i].struct_name_id == 0) {
              cur_->param_tys[i].struct_name_id = decl.struct_name_id;
            }
          }
        }
      }
    }
    locals_.clear();
    mutables_.clear();
    typevar_bindings_.clear();
    int_var_set_.clear();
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
    cur_in_overload_id_ = 0;
    for (const auto &kv : prog_.overloads) {
      for (u32 alt : kv.second) {
        if (alt == fd->name.id) {
          cur_in_overload_id_ = kv.first;
          break;
        }
      }
      if (cur_in_overload_id_)
        break;
    }
    // Look up the val spec's TypeNode for this function. If present,
    // use its children for per-param type annotations — they preserve
    // `implicit('n)` info that the FunDef's source params lose when
    // the function body omits explicit types like
    // `function phys_read(n, addr) = ...`.
    const TypeNode *sig = nullptr;
    {
      auto sit = prog_.fn_signature_node.find(fd->name.id);
      if (sit != prog_.fn_signature_node.end())
        sig = sit->second;
    }
    auto sig_param = [&](u32 i) -> const TypeNode * {
      if (sig && sig->kind == TypeNodeKind::Fn) {
        // The parser stores `(A, B) -> C` as Fn{children=[Tuple{A,B}],
        // result=C}, i.e. always exactly one child holding a Tuple.
        // Unwrap that Tuple before indexing.
        if (sig->n_children == 1 && sig->children[0] &&
            sig->children[0]->kind == TypeNodeKind::Tuple &&
            i < sig->children[0]->n_children) {
          return sig->children[0]->children[i];
        }
        if (i < sig->n_children)
          return sig->children[i];
      }
      return nullptr;
    };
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
            pty = st(SKind::FInt, 64);
        } else if (i < params.size()) {
          pty = params[i];
        } else {
          pty = st(SKind::FInt, 64);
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
        if (may_throw_funcs_.count(fd->name.id) && ret.k == SKind::Tuple &&
            ret.n_elems == 3) {
          raw_ret = ret.elems[0];
        }
        bind_typevars(rt, raw_ret);
      }
    }
    // First, allocate spec-parameter ValueIds (0..n_params-1). These
    // become the LLVM function parameters.
    std::vector<ValueId> param_vals(params.size());
    for (u32 i = 0; i < params.size(); i++)
      param_vals[i] = cur_->fresh();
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
        SType ety = (i < outer.n_elems) ? outer.elems[i] : st(SKind::FInt, 64);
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
    // Populate int_var_set_ for any source param whose declared type
    // is a Set ({8, 16, 32, 64} etc.). This lets the case-split-on-
    // bounded-set rewrite fire on uses of `os` inside helpers like
    //   function exec_alu_rm_reg(op, dest, reg, os) = {
    //     let a = v(os, dest); ...
    //   }
    // where `os` is a regular function parameter rather than a
    // let-bound name.
    if (sig && sig->kind == TypeNodeKind::Fn) {
      for (u32 i = 0; i < fd->n_params; i++) {
        const TypeNode *pt = sig_param(i);
        if (!pt || pt->kind != TypeNodeKind::Set || !pt->set_vals)
          continue;
        if (!fd->params[i]->name.valid())
          continue;
        std::vector<i64> s;
        s.reserve(pt->n_set);
        for (u32 si = 0; si < pt->n_set; si++)
          s.push_back(pt->set_vals[si]);
        int_var_set_[fd->params[i]->name.id] = std::move(s);
      }
      // Implicit params: bind a single-element set from the
      // typevar_bindings_ that the param/return walks above set up.
      // For sail-x86's `forall 'os, 'os in {8,16,32,64}.
      //   (implicit('os), bits('os)) -> ...` the spec is built once
      // per concrete 'os value, so we know `os` is statically equal
      // to that bound width. Recording it in int_var_set_ lets the
      // case-split-on-bounded-set rewrite fire on `result[(os-1)..0]`
      // and similar shapes inside the body.
      for (u32 i = 0; i < fd->n_params; i++) {
        const TypeNode *pt = sig_param(i);
        if (!pt || pt->kind != TypeNodeKind::Implicit || !pt->width_nexp)
          continue;
        if (!fd->params[i]->name.valid())
          continue;
        if (pt->width_nexp->kind != NExpKind::Var ||
            !pt->width_nexp->name.valid())
          continue;
        auto bit = typevar_bindings_.find(pt->width_nexp->name.id);
        if (bit == typevar_bindings_.end())
          continue;
        int_var_set_[fd->params[i]->name.id] = {bit->second};
      }
    }
    // If this function may throw, its return type was wrapped to
    // {T, payload, status} by enqueue_spec. Save the unwrapped (user)
    // T for body lowering and for the success-return tuple.
    bool may_throw = may_throw_funcs_.count(fd->name.id) != 0;
    SType user_ret_ty = cur_->return_ty;
    exn_landing_stack_.clear();
    if (may_throw && cur_->return_ty.k == SKind::Tuple &&
        cur_->return_ty.n_elems == 3) {
      user_ret_ty = cur_->return_ty.elems[0];
    }
    cur_user_ret_ty_ = user_ret_ty;
    expected_ty_stack_.push_back(may_throw ? user_ret_ty : cur_->return_ty);
    ValueId result = lower_expr(fd->body);
    expected_ty_stack_.pop_back();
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
      // Success return: wrap the body's result in {value, 0, 0}.
      // Each `throw` and call-site error propagation inlines its
      // own {zero, payload, 1} return at the throw/check site, so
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
    spec_return_ty_[std::string(interner_.str(cur_->name))] = cur_->return_ty;
  }

  void add_extern(const char *name, SType ret, std::vector<SType> params) {
    SModule::Extern e;
    e.name = interner_.intern(name);
    e.ret = ret;
    e.params = std::move(params);
    out_->externs.push_back(e);
  }

  std::vector<SType> expected_ty_stack_;
  // If the function currently being lowered is the body of one of
  // an operator overload's alternatives, this stores the overload
  // name id so the binop dispatch knows to keep the built-in
  // lowering instead of recursing through the overload set.
  u32 cur_in_overload_id_ = 0;
  // Cache: operator name id -> whether at least one of its overload
  // alternatives is a user-defined function (not a val-only stub).
  // Avoids re-walking prog_.overloads on every binop.
  std::unordered_map<u32, bool> overload_has_user_alt_;

  // Type variable bindings for the current specialization. When a
  // function's parameter is `bits('n)` and the spec is built with
  // FBits(8), 'n is bound to 8 here. References to 'n in expression
  // position lower to that constant.
  std::unordered_map<u32, i64> typevar_bindings_;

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
      if (it == typevar_bindings_.end())
        return false;
      *out = it->second;
      return true;
    }
    case NExpKind::Add: {
      i64 a, b;
      if (!eval_nexp(n->l, &a) || !eval_nexp(n->r, &b))
        return false;
      *out = a + b;
      return true;
    }
    case NExpKind::Sub: {
      i64 a, b;
      if (!eval_nexp(n->l, &a) || !eval_nexp(n->r, &b))
        return false;
      *out = a - b;
      return true;
    }
    case NExpKind::Mul: {
      i64 a, b;
      if (!eval_nexp(n->l, &a) || !eval_nexp(n->r, &b))
        return false;
      *out = a * b;
      return true;
    }
    case NExpKind::Neg: {
      i64 a;
      if (!eval_nexp(n->l, &a))
        return false;
      *out = -a;
      return true;
    }
    case NExpKind::App:
    default:
      return false;
    }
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
        // bits('n) -> 'n = sty.width
        if (we->kind == NExpKind::Var && we->name.valid()) {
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
              i64(sty.width) % lhs->int_val == 0) {
            typevar_bindings_[rhs->name.id] = i64(sty.width) / lhs->int_val;
          }
          if (rhs->kind == NExpKind::Const && lhs->kind == NExpKind::Var &&
              lhs->name.valid() && rhs->int_val != 0 &&
              i64(sty.width) % rhs->int_val == 0) {
            typevar_bindings_[lhs->name.id] = i64(sty.width) / rhs->int_val;
          }
        }
      }
    }
    if (tn->kind == TypeNodeKind::Tuple && sty.k == SKind::Tuple) {
      for (u32 i = 0; i < tn->n_children && i < sty.n_elems; i++) {
        bind_typevars(tn->children[i], sty.elems[i]);
      }
    }
    if (tn->kind == TypeNodeKind::Vector && sty.k == SKind::Vector) {
      // The vector's length nexp could itself be a typevar.
      if (tn->width_nexp && tn->width_nexp->kind == NExpKind::Var &&
          tn->width_nexp->name.valid()) {
        typevar_bindings_[tn->width_nexp->name.id] = i64(sty.width);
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

  // Look up the SIR type of a previously-emitted ValueId. We walk the
  // current function's instruction list backward — fine because most
  // operands are recently produced. Phase 4 will track this in a map.
  SType value_ty_for(ValueId v) {
    if (v == kInvalidValue)
      return st(SKind::Unit);
    // Parameters are 0..n_params-1 and have known types.
    if (v < u32(cur_->param_tys.size()))
      return cur_->param_tys[v];
    for (auto it = cur_->instrs.rbegin(); it != cur_->instrs.rend(); ++it) {
      if (it->result == v)
        return it->ty;
    }
    for (const auto &a : cur_->entry_allocas)
      if (a.result == v)
        return st(SKind::FInt, 64); // pointer slot — type elided
    return st(SKind::Unit);
  }

  ValueId emit(SInstr instr) {
    if (instr.k != IKind::Ret && instr.k != IKind::Store &&
        instr.k != IKind::Br && instr.k != IKind::CondBr &&
        instr.k != IKind::Label) {
      instr.result = cur_->fresh();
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
  static bool is_int_like(SKind k) {
    return k == SKind::FInt || k == SKind::FBits || k == SKind::Bool;
  }

  // Lower a bits-typed argument and return the (i64-extended value,
  // i32 width-constant) pair that the runtime helpers
  // sail_print_bits / sail_string_of_bits expect. The width comes from
  // the SSA operand's recorded SIR type, defaulting to 64 when the
  // operand isn't an FBits value. Used by every Sail-side print/render
  // builtin that maps to a `(i64, i32)` runtime ABI.
  std::pair<ValueId, ValueId> lower_bits_arg_zext_i64(Expr *child) {
    ValueId arg = lower_expr(child);
    SType at = value_ty_for(arg);
    u32 width = (at.k == SKind::FBits && at.width) ? at.width : 64;
    ValueId zarg = (at.k == SKind::FBits && width < 64)
                       ? emit_op(IKind::ZExt, st(SKind::FInt, 64), {arg})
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
    (void)emit_op(k, ty, std::move(args));
  }

  ValueId emit_const_int(i64 v, u32 width = 64) {
    SInstr i;
    i.k = IKind::ConstInt;
    i.ty = st(SKind::FInt, width);
    i.int_val = v;
    return emit(std::move(i));
  }

  // Same as emit_const_int but produces an FBits-typed constant of the
  // given width — used by literal lowering paths that pin a numeric
  // literal to a bitvector type instead of a default i64.
  ValueId emit_const_bits(i64 v, u32 width) {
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
          et = st(SKind::FInt, 64);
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
  // {value, 0, 0} tuple expected by the wrapped {T, payload, status}
  // ABI, then Rets it. Used by build_specialization's body-fall-through
  // path and by `return X` inside a may-throw function. Precondition:
  // cur_->return_ty is the wrapped tuple and `value` already has the
  // user's return type (the caller is responsible for any coerce or
  // tuple-element extract).
  void emit_throw_ok_return(ValueId value) {
    ValueId zero_payload = emit_const_int(0, 64);
    ValueId ok_status = emit_const_int(0, 64);
    ValueId ok = emit_op(IKind::MakeTuple, cur_->return_ty,
                         {value, zero_payload, ok_status});
    emit_void(IKind::Ret, cur_->return_ty, {ok});
  }

  // Emit an inline error return from the current may-throw function:
  // builds the {zero, payload, 1} tuple and Rets it. The current
  // basic block is left terminated; the caller should open a fresh
  // dead block before continuing to lower successor statements.
  // Precondition: cur_->return_ty is the wrapped {T, i64, i64} tuple
  // and cur_user_ret_ty_ is T.
  void emit_error_return_inline(ValueId payload) {
    ValueId zero_v = emit_zero_of(cur_user_ret_ty_);
    ValueId one = emit_const_int(1, 64);
    ValueId err =
        emit_op(IKind::MakeTuple, cur_->return_ty, {zero_v, payload, one});
    emit_void(IKind::Ret, cur_->return_ty, {err});
  }

  // Coerce a value to the given target SIR type by inserting zext /
  // sext / trunc instructions as needed. Used by operator lowering to
  // make mixed-width operands match.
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
    // If the source value is missing or its SIR type doesn't fit a
    // numeric LLVM type (Unit, Tuple, Str, ...), produce a fresh zero
    // of the target type. This keeps coerce safe to call from any
    // operand site and avoids IR with `void` operands or `undef`
    // references when sema couldn't infer a useful type for the
    // upstream expression.
    if (v == kInvalidValue) {
      u32 w = tw ? tw : 64;
      return emit_const_int(0, w);
    }
    SType src = value_ty_for(v);
    // Tuple → Tuple of same arity: do an element-wise coerce
    // through extract / coerce / rebuild. Necessary for the
    // alu_compute pattern where the body computes
    // \`{i64-add-result, true}\` but the function's declared
    // return is \`{bits('os), bool}\` resolved to {i8, i1}; without
    // the per-element conversion the wider tuple gets stored
    // into the narrower alloca with a type mismatch and the
    // downstream load reads garbage.
    if (src.k == SKind::Tuple && target.k == SKind::Tuple &&
        src.n_elems == target.n_elems && src.n_elems > 0) {
      bool any_diff = false;
      for (u32 i = 0; i < src.n_elems; i++) {
        if (src.elems[i].k != target.elems[i].k ||
            src.elems[i].width != target.elems[i].width) {
          any_diff = true;
          break;
        }
      }
      if (!any_diff)
        return v;
      std::vector<ValueId> coerced_elems;
      coerced_elems.reserve(src.n_elems);
      for (u32 i = 0; i < src.n_elems; i++) {
        ValueId fv = emit_tuple_field(v, i, src.elems[i]);
        coerced_elems.push_back(coerce(fv, target.elems[i]));
      }
      return emit_op(IKind::MakeTuple, target, std::move(coerced_elems));
    }
    // Non-numeric source/target (Str, Tuple, Vector) — pass through if
    // the kinds match. Otherwise we can't represent the conversion at
    // SIR level, so fall back to a zero placeholder.
    if (src.k == target.k && (src.k == SKind::Str || src.k == SKind::Tuple ||
                              src.k == SKind::Vector || src.k == SKind::Unit ||
                              src.k == SKind::Union || src.k == SKind::List)) {
      return v;
    }
    u32 sw = width_of(src);
    if (sw == 0) {
      u32 w = tw ? tw : 64;
      return emit_const_int(0, w);
    }
    if (tw == 0 || sw == tw)
      return v;
    return emit_op(tw > sw ? IKind::ZExt : IKind::Trunc, target, {v});
  }

  // Emit an entry-block alloca for a value of type `ty`. Returns the
  // ValueId that holds the resulting pointer. The instruction lives in
  // entry_allocas so the LLVM emitter can hoist it to the function entry.
  ValueId emit_alloca(SType ty) {
    SInstr i;
    i.k = IKind::Alloca;
    i.ty = ty; // ty is the *pointed-to* type; LLVM emitter prints accordingly
    i.result = cur_->fresh();
    // Entry-block allocas are emitted before any source-driven
    // instruction, so cur_loc_ is usually invalid here. Fall back to
    // the function-scope loc so codegen can attach a !dbg under the
    // DISubprogram (the verifier requires every instruction in a
    // debug-info-bearing function to have one).
    i.loc = cur_loc_.valid() ? cur_loc_ : cur_fn_loc_;
    cur_->entry_allocas.push_back(i);
    return i.result;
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
      if (prog_.registers.find(base_id) != prog_.registers.end()) {
        SType rty = lower_type_into(out_, prog_.registers.at(base_id));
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
      auto si_it = prog_.structs.find(parent_ty.struct_name_id);
      if (si_it == prog_.structs.end())
        return kInvalidValue;
      const StructInfo &si = si_it->second;
      auto fi = si.field_index.find(lhs->name.id);
      if (fi == si.field_index.end())
        return kInvalidValue;
      u32 fidx = fi->second;
      std::vector<ValueId> vals(si.field_names.size(), kInvalidValue);
      std::vector<SType> elem_tys;
      for (u32 i = 0; i < si.field_names.size(); i++) {
        SType ety =
            (i < parent_ty.n_elems) ? parent_ty.elems[i] : st(SKind::FInt, 64);
        vals[i] = emit_tuple_field(parent_val, i, ety);
        elem_tys.push_back(ety);
      }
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
      ValueId idx = lower_expr(lhs->idx_lo);
      idx = coerce(idx, st(SKind::FInt, 64));
      SType elem_ty = (parent_ty.elems && parent_ty.n_elems > 0)
                          ? parent_ty.elems[0]
                          : st(SKind::FInt, 64);
      ValueId new_elem = coerce(new_val, elem_ty);
      ValueId updated =
          emit_op(IKind::VecUpdate, parent_ty, {parent_val, idx, new_elem});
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
    idx = coerce(idx, st(SKind::FInt, 64));
    SType elem_ty = (vec_ty.elems && vec_ty.n_elems > 0) ? vec_ty.elems[0]
                                                         : st(SKind::FInt, 64);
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
    u64 mask = (slice_w >= 64) ? ~u64(0) : ((u64(1) << slice_w) - 1);
    u64 shifted_mask = mask << lo;
    u64 cleared_mask = ~shifted_mask;
    ValueId cm = emit_const_int(i64(cleared_mask), total_w);
    ValueId cleared = emit_op(IKind::And, base_ty, {base_val, cm});
    ValueId rhs_w = coerce(rhs, base_ty);
    ValueId mc = emit_const_int(i64(mask), total_w);
    ValueId masked = emit_op(IKind::And, base_ty, {rhs_w, mc});
    ValueId shamt = emit_const_int(lo, total_w);
    ValueId shifted = emit_op(IKind::Shl, base_ty, {masked, shamt});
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
    if (prog_.registers.find(base_id) != prog_.registers.end()) {
      s.ty = lower_type_into(out_, prog_.registers.at(base_id));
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

  // True if `name` is a Sail mapping — i.e. parse_mapping synthesised
  // both a forward function called `name` and a `<name>_backwards`
  // companion. Used by test_pattern / bind_pattern_locals to detect
  // mapping-in-pattern-position uses (`match insn { reg_name(rd) => ... }`).
  bool is_mapping_pattern(Symbol name) const {
    if (!name.valid())
      return false;
    if (prog_.globals.find(name.id) == prog_.globals.end())
      return false;
    std::string back = std::string(interner_.str(name)) + "_backwards";
    Symbol bs = interner_.intern(back);
    return prog_.globals.find(bs.id) != prog_.globals.end();
  }

  // SIR type of the lhs (forward result type) of a mapping. Used to
  // bind the inner pattern var of a mapping pattern to the right
  // SType after calling the backwards companion.
  SType mapping_backwards_return_ty(Symbol name) {
    std::string back = std::string(interner_.str(name)) + "_backwards";
    Symbol bs = interner_.intern(back);
    auto it = prog_.globals.find(bs.id);
    if (it == prog_.globals.end() || !it->second ||
        it->second->kind != TypeKind::Fn)
      return st(SKind::FInt, 64);
    return lower_type_into(out_, it->second->result);
  }

  // Number of bits in a BitsLit literal's source text (`0x12` -> 8,
  // `0b1010` -> 4). Returns 0 for anything unrecognised.
  u32 bits_lit_width(Symbol text_sym) const {
    std::string text(interner_.str(text_sym));
    if (text.size() < 2 || text[0] != '0')
      return 0;
    u32 w = 0;
    if (text[1] == 'x' || text[1] == 'X') {
      for (size_t i = 2; i < text.size(); i++) {
        char c = text[i];
        if (c == '_')
          continue;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
            (c >= 'A' && c <= 'F'))
          w += 4;
      }
      return w;
    }
    if (text[1] == 'b' || text[1] == 'B') {
      for (size_t i = 2; i < text.size(); i++) {
        char c = text[i];
        if (c == '_')
          continue;
        if (c == '0' || c == '1')
          w += 1;
      }
      return w;
    }
    return 0;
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
      auto eit = prog_.enum_variant_value.find(p->name.id);
      if (eit != prog_.enum_variant_value.end()) {
        u32 w = scrut_ty.width ? scrut_ty.width : 64;
        ValueId k = emit_const_int(eit->second, w);
        return emit_bool_op(IKind::ICmpEq, scrut, k);
      }
      auto uvr = prog_.union_variant_ref.find(p->name.id);
      if (uvr != prog_.union_variant_ref.end() && uvr->second.arity == 0 &&
          scrut_ty.k == SKind::Union) {
        // Nullary union variant: just compare the tag.
        ValueId tag = emit_op(IKind::UnionTag, st(SKind::FInt, 64), {scrut});
        ValueId k = emit_const_int(uvr->second.tag);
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
      Expr tmp{};
      tmp.kind = ExprKind::BitsLit;
      tmp.name = p->name;
      ValueId k = lower_expr(&tmp);
      return emit_bool_op(IKind::ICmpEq, scrut, k);
    }
    case PatKind::StringLit: {
      // Compare via runtime sail_string_eq.
      if (scrut_ty.k != SKind::Str)
        return emit_const_int(0, 1);
      Expr tmp{};
      tmp.kind = ExprKind::StringLit;
      tmp.name = p->name;
      ValueId k = lower_expr(&tmp);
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
        std::string nm(interner_.str(p->name));
        if ((nm == "Nil" || nm == "nil") && p->n_children == 0) {
          return emit_call("sail_list_is_empty", st(SKind::Bool), {scrut});
        }
        if (nm == "Cons" && p->n_children == 2) {
          ValueId empty =
              emit_call("sail_list_is_empty", st(SKind::Bool), {scrut});
          ValueId notempty = emit_op(IKind::Not, st(SKind::Bool), {empty});
          ValueId h = emit_call("sail_list_head", st(SKind::FInt, 64), {scrut});
          ValueId t_ = emit_call("sail_list_tail", st(SKind::List), {scrut});
          ValueId hc = test_pattern(p->children[0], h, st(SKind::FInt, 64));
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
      auto eit = prog_.enum_variant_value.find(p->name.id);
      if (eit != prog_.enum_variant_value.end() && p->n_children == 0) {
        u32 w = scrut_ty.width ? scrut_ty.width : 64;
        ValueId k = emit_const_int(eit->second, w);
        return emit_bool_op(IKind::ICmpEq, scrut, k);
      }
      // Union variant pattern: tag check AND each payload sub-pattern.
      auto uvr = prog_.union_variant_ref.find(p->name.id);
      if (uvr != prog_.union_variant_ref.end() && scrut_ty.k == SKind::Union) {
        ValueId tag = emit_op(IKind::UnionTag, st(SKind::FInt, 64), {scrut});
        ValueId k = emit_const_int(uvr->second.tag);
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
        const std::vector<SType> *payload =
            union_variant_payload(uvr->second.union_id, uvr->second.tag);
        ValueId sub_acc = emit_const_int(1, 1);
        for (u32 i = 0; i < p->n_children; i++) {
          SType ety = (payload && i < payload->size()) ? (*payload)[i]
                                                       : st(SKind::FInt, 64);
          ValueId child = emit_union_get_field(scrut, uvr->second.tag, i, ety);
          ValueId sub = test_pattern(p->children[i], child, ety);
          sub_acc = emit_bool_op(IKind::And, sub_acc, sub);
        }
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
      // AND together the per-named-field matches. Look up each
      // pattern field's index in the struct registry and emit a
      // TupleField extract for it.
      if (scrut_ty.k != SKind::Tuple || scrut_ty.struct_name_id == 0) {
        return emit_const_int(1, 1);
      }
      auto sit = prog_.structs.find(scrut_ty.struct_name_id);
      if (sit == prog_.structs.end())
        return emit_const_int(1, 1);
      const StructInfo &si = sit->second;
      ValueId acc = emit_const_int(1, 1);
      for (u32 i = 0; i < p->n_fields; i++) {
        auto fi = si.field_index.find(p->fields[i].name.id);
        if (fi == si.field_index.end())
          continue;
        u32 idx = fi->second;
        SType ety = (idx < scrut_ty.n_elems) ? scrut_ty.elems[idx]
                                             : st(SKind::FInt, 64);
        ValueId child = emit_tuple_field(scrut, idx, ety);
        ValueId child_cond = test_pattern(p->fields[i].pat, child, ety);
        acc = emit_bool_op(IKind::And, acc, child_cond);
      }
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
      // p0 @ p1 @ ... @ pN on a bitvector scrutinee. Each child has
      // a known static width; walk left-to-right laying them out
      // with the first child occupying the HIGH bits (Sail dec
      // order). For each child, extract its slice from the
      // scrutinee and recursively test_pattern the child against
      // that slice, ANDing all results.
      if (scrut_ty.k != SKind::FBits)
        return emit_const_int(0, 1);
      u32 total = scrut_ty.width;
      std::vector<u32> widths(p->n_children, 0);
      u32 sum = 0;
      for (u32 i = 0; i < p->n_children; i++) {
        widths[i] = concat_child_width(p->children[i]);
        sum += widths[i];
      }
      if (sum == 0 || sum > total)
        return emit_const_int(0, 1);
      ValueId acc = emit_const_int(1, 1);
      u32 consumed = 0;
      for (u32 i = 0; i < p->n_children; i++) {
        u32 w = widths[i];
        if (w == 0)
          return emit_const_int(0, 1);
        u32 lo = total - consumed - w;
        ValueId slice = emit_bits_slice(scrut, scrut_ty, lo, w);
        SType sty = st(SKind::FBits, w);
        ValueId sub = test_pattern(p->children[i], slice, sty);
        acc = emit_bool_op(IKind::And, acc, sub);
        consumed += w;
      }
      return acc;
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
      // constructor patterns mis-parsed as Vars, not bindings.
      bool is_enum_variant = prog_.enum_variant_value.find(p->name.id) !=
                             prog_.enum_variant_value.end();
      auto uvr = prog_.union_variant_ref.find(p->name.id);
      bool is_nullary_union =
          (uvr != prog_.union_variant_ref.end() && uvr->second.arity == 0);
      if (!is_enum_variant && !is_nullary_union) {
        locals_[p->name.id] = scrut;
      }
      return;
    }
    if (p->kind == PatKind::Tuple) {
      for (u32 i = 0; i < p->n_children; i++) {
        if (i >= scrut_ty.n_elems)
          break;
        SType ety = scrut_ty.elems[i];
        ValueId child = emit_tuple_field(scrut, i, ety);
        bind_pattern_locals(p->children[i], child, ety);
      }
    }
    if (p->kind == PatKind::Constructor) {
      // list(int) constructor: Cons(h, t) over an SKind::List
      // scrutinee. Extract head/tail via the runtime helpers and
      // recursively bind into the sub-patterns. Nil() binds nothing.
      if (scrut_ty.k == SKind::List) {
        std::string nm(interner_.str(p->name));
        if (nm == "Cons" && p->n_children == 2) {
          ValueId h = emit_call("sail_list_head", st(SKind::FInt, 64), {scrut});
          ValueId t_ = emit_call("sail_list_tail", st(SKind::List), {scrut});
          bind_pattern_locals(p->children[0], h, st(SKind::FInt, 64));
          bind_pattern_locals(p->children[1], t_, st(SKind::List));
          return;
        }
        if (nm == "Nil" || nm == "nil")
          return;
      }
      // Mapping pattern: bind the inner pattern var(s) to the result
      // of the synthesised `<name>_backwards` companion. test_pattern
      // already returned true for this case, so the binding is the
      // only thing we need here.
      if (p->n_children == 1 && is_mapping_pattern(p->name)) {
        SType lhs_ty = mapping_backwards_return_ty(p->name);
        std::string back = std::string(interner_.str(p->name)) + "_backwards";
        ValueId v = emit_call(back.c_str(), lhs_ty, {scrut});
        bind_pattern_locals(p->children[0], v, lhs_ty);
        return;
      }
      // Union pattern: extract each payload field at the variant's
      // declared SIR type via UnionGetField.
      auto uvr = prog_.union_variant_ref.find(p->name.id);
      if (uvr != prog_.union_variant_ref.end() && scrut_ty.k == SKind::Union) {
        const std::vector<SType> *payload =
            union_variant_payload(uvr->second.union_id, uvr->second.tag);
        for (u32 i = 0; i < p->n_children; i++) {
          SType ety = (payload && i < payload->size()) ? (*payload)[i]
                                                       : st(SKind::FInt, 64);
          ValueId child = emit_union_get_field(scrut, uvr->second.tag, i, ety);
          bind_pattern_locals(p->children[i], child, ety);
        }
      } else {
        // Extraction isn't possible (scrut isn't a union value).
        // Bind each sub-pattern to a fresh zero so the body can lower.
        for (u32 i = 0; i < p->n_children; i++) {
          ValueId zero = emit_const_int(0);
          bind_pattern_locals(p->children[i], zero, st(SKind::FInt, 64));
        }
      }
    }
    if (p->kind == PatKind::Struct) {
      if (scrut_ty.k == SKind::Tuple && scrut_ty.struct_name_id != 0) {
        auto sit = prog_.structs.find(scrut_ty.struct_name_id);
        if (sit != prog_.structs.end()) {
          const StructInfo &si = sit->second;
          for (u32 i = 0; i < p->n_fields; i++) {
            auto fi = si.field_index.find(p->fields[i].name.id);
            if (fi == si.field_index.end())
              continue;
            u32 idx = fi->second;
            SType ety = (idx < scrut_ty.n_elems) ? scrut_ty.elems[idx]
                                                 : st(SKind::FInt, 64);
            ValueId child = emit_tuple_field(scrut, idx, ety);
            bind_pattern_locals(p->fields[i].pat, child, ety);
          }
        }
      }
    }
    if (p->kind == PatKind::Typed && p->inner) {
      bind_pattern_locals(p->inner, scrut, scrut_ty);
    }
    if (p->kind == PatKind::As) {
      if (p->inner)
        bind_pattern_locals(p->inner, scrut, scrut_ty);
      if (p->name.valid())
        locals_[p->name.id] = scrut;
    }
    if (p->kind == PatKind::Tuple && scrut_ty.k != SKind::Tuple) {
      // Same fallback for tuple patterns where the scrut isn't a tuple.
      for (u32 i = 0; i < p->n_children; i++) {
        ValueId zero = emit_const_int(0);
        bind_pattern_locals(p->children[i], zero, st(SKind::FInt, 64));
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
      if (scrut_ty.k != SKind::FBits)
        return;
      u32 total = scrut_ty.width;
      std::vector<u32> widths(p->n_children, 0);
      u32 sum = 0;
      for (u32 i = 0; i < p->n_children; i++) {
        widths[i] = concat_child_width(p->children[i]);
        sum += widths[i];
      }
      if (sum == 0 || sum > total)
        return;
      u32 consumed = 0;
      for (u32 i = 0; i < p->n_children; i++) {
        u32 w = widths[i];
        if (w == 0)
          return;
        u32 lo = total - consumed - w;
        ValueId slice = emit_bits_slice(scrut, scrut_ty, lo, w);
        bind_pattern_locals(p->children[i], slice, st(SKind::FBits, w));
        consumed += w;
      }
    }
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
      std::string text(interner_.str(e->name));
      u32 width = 0;
      u64 value = 0;
      if (text.size() >= 2 && text[0] == '0' &&
          (text[1] == 'x' || text[1] == 'X')) {
        for (size_t i = 2; i < text.size(); i++) {
          char c = text[i];
          if (c == '_')
            continue;
          int d = 0;
          if (c >= '0' && c <= '9')
            d = c - '0';
          else if (c >= 'a' && c <= 'f')
            d = 10 + c - 'a';
          else if (c >= 'A' && c <= 'F')
            d = 10 + c - 'A';
          else
            continue;
          value = (value << 4) | u64(d);
          width += 4;
        }
      } else if (text.size() >= 2 && text[0] == '0' &&
                 (text[1] == 'b' || text[1] == 'B')) {
        for (size_t i = 2; i < text.size(); i++) {
          char c = text[i];
          if (c == '_')
            continue;
          if (c != '0' && c != '1')
            continue;
          value = (value << 1) | u64(c - '0');
          width += 1;
        }
      }
      if (width == 0)
        width = 1;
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
      return emit_const_bits(i64(value), target_w);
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
      auto rit = prog_.registers.find(e->name.id);
      if (rit != prog_.registers.end()) {
        SType rty = lower_type_into(out_, rit->second);
        // Registers whose declared type is Unit (unknown / vector /
        // unsupported) get a placeholder i64 layout — see the
        // emitter's matching fallback for global declarations.
        if (rty.k == SKind::Unit)
          rty = st(SKind::FInt, 64);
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
      // Enum variant in expression position: emit its tag value.
      auto eit = prog_.enum_variant_value.find(e->name.id);
      if (eit != prog_.enum_variant_value.end()) {
        return emit_const_int(eit->second);
      }
      // Nullary union variant in expression position: emit a
      // UnionMake with no payload arguments. The codegen layer
      // sizes the union storage from the SModule registry, so we
      // don't need to know variant byte sizes here.
      auto uvr = prog_.union_variant_ref.find(e->name.id);
      if (uvr != prog_.union_variant_ref.end() && uvr->second.arity == 0) {
        return emit_union_make(uvr->second.union_id, uvr->second.tag, {});
      }
      // Type variable in expression position (`'n`, `'eb`, ...).
      // If the current spec bound this typevar to a width, return
      // that constant; otherwise fall back to zero.
      std::string nm(interner_.str(e->name));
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
      ValueId last = kInvalidValue;
      for (u32 i = 0; i < e->n_children; i++) {
        last = lower_expr(e->children[i]);
      }
      return last;
    }
    case ExprKind::Call: {
      std::string name(interner_.str(e->name));
      // list(int) builtins. Routed to runtime helpers; the SIR
      // sees lists as opaque pointers (SKind::List). Element type
      // isn't tracked — non-int element types ride through the
      // same i64 head slot via implicit zext/trunc at use sites.
      if ((name == "Nil" || name == "nil") && e->n_children == 0) {
        return emit_call("sail_list_nil", st(SKind::List), {});
      }
      if (name == "Cons" && e->n_children == 2) {
        ValueId h = lower_expr(e->children[0]);
        ValueId t_ = lower_expr(e->children[1]);
        h = coerce(h, st(SKind::FInt, 64));
        return emit_call("sail_list_cons", st(SKind::List), {h, t_});
      }
      if ((name == "head" || name == "list_head") && e->n_children == 1) {
        ValueId l = lower_expr(e->children[0]);
        return emit_call("sail_list_head", st(SKind::FInt, 64), {l});
      }
      if ((name == "tail" || name == "list_tail") && e->n_children == 1) {
        ValueId l = lower_expr(e->children[0]);
        return emit_call("sail_list_tail", st(SKind::List), {l});
      }
      if ((name == "is_empty" || name == "list_is_empty") &&
          e->n_children == 1) {
        ValueId l = lower_expr(e->children[0]);
        return emit_call("sail_list_is_empty", st(SKind::Bool), {l});
      }
      if ((name == "list_length" || name == "length_list") &&
          e->n_children == 1) {
        // Disambiguate from `length` of a bitvector — only route to
        // sail_list_length when the arg actually has list type.
        ValueId l = lower_expr(e->children[0]);
        return emit_call("sail_list_length", st(SKind::FInt, 64), {l});
      }
      // Bitvector concat: a @ b. Result width = width(a) + width(b).
      if (name == "@" && e->n_children == 2) {
        ValueId a = lower_expr(e->children[0]);
        ValueId b = lower_expr(e->children[1]);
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
      // Built-in arithmetic / comparison operators.
      // Operator overload dispatch: if the operator is shadowed by
      // a user `overload` declaration AND at least one alternative
      // is a user-defined function (not a val-only stub), AND we
      // aren't currently inside one of the alternatives' bodies,
      // route the call through the overload set. The
      // overload_has_user_alt_ map is populated lazily.
      bool dispatch_via_overload = false;
      if (e->n_children == 2 && cur_in_overload_id_ != e->name.id) {
        auto cit = overload_has_user_alt_.find(e->name.id);
        if (cit == overload_has_user_alt_.end()) {
          bool any_user = false;
          auto oit = prog_.overloads.find(e->name.id);
          if (oit != prog_.overloads.end()) {
            for (u32 alt : oit->second) {
              if (funcs_by_name_.find(alt) != funcs_by_name_.end()) {
                any_user = true;
                break;
              }
            }
          }
          overload_has_user_alt_[e->name.id] = any_user;
          dispatch_via_overload = any_user;
        } else {
          dispatch_via_overload = cit->second;
        }
      }
      // Logical and / or (Sail's &&, ||): lower as bool binops.
      // We don't yet implement true short-circuit evaluation, but
      // we do correctly produce a Bool result and avoid the
      // user-function call path that would otherwise mangle the
      // operator name into a symbol.
      if ((name == "&&" || name == "||") && e->n_children == 2) {
        ValueId a = coerce(lower_expr(e->children[0]), st(SKind::Bool));
        ValueId b = coerce(lower_expr(e->children[1]), st(SKind::Bool));
        return emit_bool_op((name == "&&") ? IKind::And : IKind::Or, a, b);
      }
      if (is_known_arith_op(name) && e->n_children == 2 &&
          !dispatch_via_overload) {
        ValueId a = lower_expr(e->children[0]);
        ValueId b = lower_expr(e->children[1]);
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
          rty = st(SKind::FBits, wa > wb ? wa : wb);
        } else if (ta.k == SKind::FBits) {
          // bits(N) op int: bits(N) with modular wrap.
          rty = st(SKind::FBits, wa);
        } else if (tb.k == SKind::FBits && ta.k == SKind::FInt) {
          // int op bits(N): keep the int kind so a (instr & 0xfff)
          // pattern returns an int (the masking literal is just a
          // bits-shaped constant). The bits operand is widened.
          rty = st(SKind::FInt, wa > wb ? wa : wb);
        } else if (ta.k == SKind::Bool && tb.k == SKind::Bool) {
          rty = st(SKind::Bool);
        } else {
          rty = st(SKind::FInt, wa > wb ? wa : wb);
        }
        // Coerce both operands to match rty so LLVM accepts the binop.
        a = coerce(a, rty);
        b = coerce(b, rty);
        return emit_op(arith_op_kind(name), rty, {a, b});
      }
      if (is_known_cmp_op(name) && e->n_children == 2) {
        ValueId a = lower_expr(e->children[0]);
        ValueId b = lower_expr(e->children[1]);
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
        // Coerce both operands to a common type. Pick the wider one
        // so we don't lose information.
        SType ta = value_ty_for(a);
        SType tb = value_ty_for(b);
        u32 wa = type_bit_width(ta);
        u32 wb = type_bit_width(tb);
        u32 w = wa > wb ? wa : wb;
        SType common = (ta.k == SKind::FBits || tb.k == SKind::FBits)
                           ? st(SKind::FBits, w)
                           : st(SKind::FInt, w);
        a = coerce(a, common);
        b = coerce(b, common);
        return emit_op(cmp_op_kind(name), st(SKind::Bool), {a, b});
      }
      // Unary built-ins
      if (name == "neg" && e->n_children == 1) {
        ValueId x = lower_expr(e->children[0]);
        return emit_op(IKind::Neg, st(SKind::FInt, 64), {x});
      }
      if ((name == "not" || name == "not_bool") && e->n_children == 1) {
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
        ValueId mask = emit_const_int(-1, w);
        // emit_const_int emits FInt — we need it to match xt.
        return emit_op(IKind::Xor, rty, {coerce(x, rty), coerce(mask, rty)});
      }
      // option / list constructors and other zero-impl builtins:
      // lower as a constant 0 placeholder so the IR doesn't reference
      // an undefined function symbol. BUT: if the name is also a
      // user-defined union variant, fall through to the variant
      // constructor path below — the user's definition takes
      // precedence over the stdlib stub.
      if ((name == "None" || name == "Some" || name == "Nil" ||
           name == "Cons" || name == "Ok" || name == "Err" || name == "head" ||
           name == "tail" || name == "list_length" || name == "vector_init") &&
          prog_.union_variant_ref.find(e->name.id) ==
              prog_.union_variant_ref.end()) {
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
      {
        auto mit = prog_.bitfield_mk.find(e->name.id);
        if (mit != prog_.bitfield_mk.end() && e->n_children == 1) {
          return lower_expr(e->children[0]);
        }
      }
      // to_bits(N, v) — convert an int to a fixed-width bitvector.
      // The first arg is the width (must be a compile-time literal),
      // the second is the value.
      if (name == "to_bits" && e->n_children == 2 && e->children[0] &&
          e->children[0]->kind == ExprKind::IntLit) {
        u32 w = u32(e->children[0]->int_val);
        if (w == 0 || w > 64)
          w = 64;
        ValueId v = lower_expr(e->children[1]);
        // coerce to FBits(w).
        return coerce(v, st(SKind::FBits, w));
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
        if (e->n_children == 1 && e->children[0] &&
            e->children[0]->kind == ExprKind::IntLit) {
          w = u32(e->children[0]->int_val);
        } else if (e->type) {
          SType tt = lower_type_into(out_, static_cast<Type *>(e->type));
          if (tt.k == SKind::FBits && tt.width > 0)
            w = tt.width;
        } else if (!expected_ty_stack_.empty() &&
                   expected_ty_stack_.back().k == SKind::FBits &&
                   expected_ty_stack_.back().width > 0) {
          w = expected_ty_stack_.back().width;
        }
        if (w == 0)
          w = 64;
        if (all_one) {
          // -1 sign-extends to all-ones in any LLVM iN.
          return emit_const_int(-1, w);
        }
        return emit_const_int(0, w);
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
      if ((name == "unsigned" || name == "sail_unsigned") &&
          e->n_children == 1) {
        ValueId v = lower_expr(e->children[0]);
        SType vt = value_ty_for(v);
        if (vt.k == SKind::FBits && vt.width < 64) {
          return emit_op(IKind::ZExt, st(SKind::FInt, 64), {v});
        }
        return v;
      }
      if ((name == "signed" || name == "sail_signed") && e->n_children == 1) {
        ValueId v = lower_expr(e->children[0]);
        SType vt = value_ty_for(v);
        if (vt.k == SKind::FBits && vt.width < 64) {
          return emit_op(IKind::SExt, st(SKind::FInt, 64), {v});
        }
        return v;
      }
      if ((name == "zero_extend" || name == "sail_zero_extend" ||
           name == "sign_extend" || name == "sail_sign_extend") &&
          e->n_children >= 1) {
        bool is_sign = (name == "sign_extend" || name == "sail_sign_extend");
        // The Sail prelude declares
        //   zero_extend : (implicit('m), bits('n)) -> bits('m)
        // so the bitvector value is always the LAST argument. The
        // optional leading argument is the explicit target width
        // (an int expression that fills the implicit('m) slot).
        // Recognise both `zero_extend(value)` and
        // `zero_extend(width, value)` shapes.
        Expr *val_child = e->children[e->n_children - 1];
        Expr *width_child = (e->n_children >= 2) ? e->children[0] : nullptr;
        ValueId v = lower_expr(val_child);
        SType vt = value_ty_for(v);
        u32 target_w = 0;
        if (width_child && width_child->kind == ExprKind::IntLit) {
          target_w = u32(width_child->int_val);
        }
        if (target_w == 0 && e->type) {
          SType tt = lower_type_into(out_, static_cast<Type *>(e->type));
          if (tt.k == SKind::FBits)
            target_w = tt.width;
        }
        if (target_w == 0)
          target_w = 64;
        if (vt.k == SKind::FBits && target_w > vt.width) {
          return emit_op(is_sign ? IKind::SExt : IKind::ZExt,
                         st(SKind::FBits, target_w), {v});
        }
        return v;
      }
      if ((name == "truncate" || name == "sail_truncate") &&
          e->n_children >= 1) {
        ValueId v = lower_expr(e->children[0]);
        u32 target_w = 0;
        if (e->n_children >= 2 && e->children[1]->kind == ExprKind::IntLit) {
          target_w = u32(e->children[1]->int_val);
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
      auto uvr = prog_.union_variant_ref.find(e->name.id);
      if (uvr != prog_.union_variant_ref.end()) {
        const auto &uref = uvr->second;
        const std::vector<SType> *expected_tys =
            union_variant_payload(uref.union_id, uref.tag);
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
        return emit_union_make(uref.union_id, uref.tag, std::move(vals));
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
      {
        auto oit = prog_.overloads.find(e->name.id);
        if (oit != prog_.overloads.end() && !oit->second.empty()) {
          // Lower every arg once so we can read its SIR type for
          // comparison. Value numbering keeps the lowering dup-free.
          std::vector<SType> arg_tys;
          arg_tys.reserve(e->n_children);
          for (u32 ci = 0; ci < e->n_children; ci++) {
            ValueId av = lower_expr(e->children[ci]);
            arg_tys.push_back(value_ty_for(av));
          }
          u32 pick = oit->second[0];
          for (u32 alt_id : oit->second) {
            auto fit = prog_.globals.find(alt_id);
            if (fit == prog_.globals.end() || !fit->second ||
                fit->second->kind != TypeKind::Fn)
              continue;
            const Type *fn = fit->second;
            if (fn->n_children == 0)
              continue;
            // The parser stores f(A,B)->C as Fn{[Tuple{A,B}], C}
            // but f(A)->C as Fn{[A], C} (no tuple wrapper for
            // arity 1). Use a small helper that handles both
            // shapes.
            auto src_param_at = [&](u32 i) -> const Type * {
              if (fn->n_children == 1 && fn->children[0] &&
                  fn->children[0]->kind == TypeKind::Tuple) {
                const Type *tup = fn->children[0];
                return i < tup->n_children ? tup->children[i] : nullptr;
              }
              return i < fn->n_children ? fn->children[i] : nullptr;
            };
            u32 src_n = 0;
            if (fn->n_children == 1 && fn->children[0] &&
                fn->children[0]->kind == TypeKind::Tuple) {
              src_n = fn->children[0]->n_children;
            } else {
              src_n = fn->n_children;
            }
            // Implicit params lower to TypeKind::Unknown.
            u32 implicit_n = 0;
            for (u32 k = 0; k < src_n; k++) {
              const Type *t = src_param_at(k);
              if (t && t->kind == TypeKind::Unknown)
                implicit_n++;
              else
                break;
            }
            bool elided = (src_n - implicit_n) == arg_tys.size();
            bool explicit_match = src_n == arg_tys.size();
            if (!elided && !explicit_match)
              continue;
            bool all_match = true;
            for (u32 ai = 0; ai < arg_tys.size(); ai++) {
              u32 pi = elided ? (implicit_n + ai) : ai;
              const Type *pt = src_param_at(pi);
              if (!pt) {
                all_match = false;
                break;
              }
              SType pty = lower_type_into(out_, pt);
              // Check whether the source Type's Bits had a literal
              // width. lower_type_into defaults width=0 to 64,
              // which would force the picker to compare an arg
              // FBits 8 against a "default 64" — this is wrong for
              // polymorphic `bits('n)` params, where any width
              // should match.
              bool src_bits_polymorphic =
                  pt->kind == TypeKind::Bits && pt->width == 0;
              const SType &aty = arg_tys[ai];
              if (pty.k == SKind::Unit) {
                continue; // Unknown declared type — accept.
              }
              if (pty.k != aty.k) {
                all_match = false;
                break;
              }
              // For Bits, the declared width has to match the
              // call's arg width. Without this, an overload set
              // like `show = {show_b8, show_b16, show_b32}` would
              // pick show_b8 for every bits arg because all three
              // have FBits-typed first params. Skip this check
              // when the source param is polymorphic-width
              // `bits('n)` — any concrete width matches.
              if (!src_bits_polymorphic &&
                  (pty.k == SKind::FBits || pty.k == SKind::FInt) &&
                  pty.width != 0 && aty.width != 0 && pty.width != aty.width) {
                all_match = false;
                break;
              }
              if (pty.k == SKind::Tuple && pty.struct_name_id != 0 &&
                  aty.struct_name_id != 0 &&
                  pty.struct_name_id != aty.struct_name_id) {
                all_match = false;
                break;
              }
              if (pty.k == SKind::Union &&
                  pty.struct_name_id != aty.struct_name_id) {
                all_match = false;
                break;
              }
            }
            if (all_match) {
              pick = alt_id;
              break;
            }
          }
          resolved_id = pick;
        }
      }
      // User-defined function: specialize on the call-site arg types.
      // Lower the args, gather their concrete SIR types, look up or
      // build a specialization with that signature. Unit-typed args
      // are dropped so the LLVM function doesn't end up with a
      // void parameter.
      auto user_it = funcs_by_name_.find(resolved_id);
      if (user_it != funcs_by_name_.end()) {
        FunDef *callee_fd = user_it->second;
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
        bool callee_has_poly_param = false;
        {
          auto git0 = prog_.globals.find(callee_fd->name.id);
          if (git0 != prog_.globals.end() && git0->second &&
              git0->second->kind == TypeKind::Fn) {
            const Type *fnt0 = git0->second;
            for (u32 ci = 0; ci < fnt0->n_children && !callee_has_poly_param;
                 ci++) {
              const Type *pt = fnt0->children[ci];
              if (!pt)
                continue;
              if (pt->kind == TypeKind::Bits && pt->width == 0)
                callee_has_poly_param = true;
            }
          }
          auto sit0 = prog_.fn_signature_node.find(callee_fd->name.id);
          if (sit0 != prog_.fn_signature_node.end() && sit0->second) {
            const TypeNode *fn_tn0 = sit0->second;
            auto walk_param = [&](const TypeNode *p) {
              if (!p)
                return;
              if (p->kind == TypeNodeKind::Implicit)
                callee_has_poly_param = true;
              if ((p->kind == TypeNodeKind::IntLit ||
                   p->kind == TypeNodeKind::Atom ||
                   p->kind == TypeNodeKind::Range ||
                   p->kind == TypeNodeKind::Bits) &&
                  p->width_nexp && p->width_nexp->kind == NExpKind::Var)
                callee_has_poly_param = true;
            };
            if (fn_tn0->n_children == 1 && fn_tn0->children[0] &&
                fn_tn0->children[0]->kind == TypeNodeKind::Tuple) {
              const TypeNode *tup = fn_tn0->children[0];
              for (u32 ci = 0; ci < tup->n_children; ci++)
                walk_param(tup->children[ci]);
            } else {
              for (u32 ci = 0; ci < fn_tn0->n_children; ci++)
                walk_param(fn_tn0->children[ci]);
            }
          }
        }
        if (callee_has_poly_param) {
          for (u32 i = 0; i < e->n_children; i++) {
            Expr *arg = e->children[i];
            if (arg && arg->kind == ExprKind::If && arg->then_e &&
                arg->else_e && arg->then_e->kind == ExprKind::IntLit &&
                arg->else_e->kind == ExprKind::IntLit) {
              ValueId cond = lower_expr(arg->cond);
              cond = coerce(cond, st(SKind::Bool));
              u32 bb_then = cur_->fresh_block();
              u32 bb_else = cur_->fresh_block();
              u32 bb_join = cur_->fresh_block();
              emit_cond_br(cond, bb_then, bb_else);

              Expr **mut_children = const_cast<Expr **>(e->children);
              Expr *saved = mut_children[i];

              emit_label(bb_then);
              mut_children[i] = arg->then_e;
              ValueId v_then = lower_expr(e);
              SType result_ty = value_ty_for(v_then);
              ValueId slot = (result_ty.k != SKind::Unit)
                                 ? emit_alloca(result_ty)
                                 : kInvalidValue;
              if (slot != kInvalidValue) {
                v_then = coerce(v_then, result_ty);
                emit_store(slot, v_then, result_ty);
              }
              emit_br(bb_join);

              emit_label(bb_else);
              mut_children[i] = arg->else_e;
              ValueId v_else = lower_expr(e);
              if (slot != kInvalidValue) {
                v_else = coerce(v_else, result_ty);
                emit_store(slot, v_else, result_ty);
              }
              emit_br(bb_join);

              mut_children[i] = saved;

              emit_label(bb_join);
              if (slot != kInvalidValue)
                return emit_load(slot, result_ty);
              return kInvalidValue;
            }
          }
          // Second case-split form: an int arg shaped like Var(x)
          // or `Op(Var(x), IntLit(k))` where x is an immutable let-
          // bound name with a tracked finite value set. Generates a
          // cascaded `if x == v_k then call_with_lit(eval(v_k))`
          // chain so each branch sees a literal at the call site.
          for (u32 i = 0; i < e->n_children; i++) {
            Expr *arg = e->children[i];
            if (!arg)
              continue;
            Expr *var_e = nullptr;
            std::string opn;
            i64 op_rhs = 0;
            bool has_op = false;
            if (arg->kind == ExprKind::Var) {
              var_e = arg;
            } else if (arg->kind == ExprKind::Call && arg->n_children == 2 &&
                       arg->children[0] &&
                       arg->children[0]->kind == ExprKind::Var &&
                       arg->children[1] &&
                       arg->children[1]->kind == ExprKind::IntLit) {
              opn = std::string(interner_.str(arg->name));
              if (opn == "/" || opn == "*" || opn == "+" || opn == "-") {
                var_e = arg->children[0];
                has_op = true;
                op_rhs = arg->children[1]->int_val;
              }
            }
            if (!var_e)
              continue;
            auto vit = int_var_set_.find(var_e->name.id);
            if (vit == int_var_set_.end() || vit->second.empty())
              continue;
            const std::vector<i64> vals = vit->second;

            ValueId xv = lower_expr(var_e);
            xv = coerce(xv, st(SKind::FInt, 64));

            Expr **mut_children = const_cast<Expr **>(e->children);
            Expr *saved = mut_children[i];

            std::vector<Expr> synth_lits(vals.size());
            for (size_t k = 0; k < vals.size(); k++) {
              i64 vv = vals[k];
              i64 result_v = vv;
              if (has_op) {
                if (opn == "/")
                  result_v = (op_rhs != 0) ? vv / op_rhs : 0;
                else if (opn == "*")
                  result_v = vv * op_rhs;
                else if (opn == "+")
                  result_v = vv + op_rhs;
                else if (opn == "-")
                  result_v = vv - op_rhs;
              }
              synth_lits[k].kind = ExprKind::IntLit;
              synth_lits[k].int_val = result_v;
            }

            u32 bb_join = cur_->fresh_block();
            ValueId slot = kInvalidValue;
            SType result_ty = st(SKind::Unit);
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
              mut_children[i] = &synth_lits[k];
              ValueId vk = lower_expr(e);
              mut_children[i] = saved;
              if (k == 0) {
                result_ty = value_ty_for(vk);
                // Heuristic: when the set values appear to represent
                // widths (the first arm's bitvector result is exactly
                // vals[0] bits wide), pick the widest set value as
                // the slot width. Without this, sets like {8,16,32,64}
                // truncate every arm down to 8 bits via the slot.
                // alu_compute returns (bits('n), bool); also widen any
                // FBits element of a tuple result.
                if (!vals.empty() && vals.back() > vals.front()) {
                  if (result_ty.k == SKind::FBits &&
                      result_ty.width == u32(vals.front())) {
                    result_ty = st(SKind::FBits, u32(vals.back()));
                  } else if (result_ty.k == SKind::Tuple) {
                    std::vector<SType> elems;
                    elems.reserve(result_ty.n_elems);
                    bool any_widen = false;
                    for (u32 ei = 0; ei < result_ty.n_elems; ei++) {
                      SType e = result_ty.elems[ei];
                      if (e.k == SKind::FBits && e.width == u32(vals.front())) {
                        e = st(SKind::FBits, u32(vals.back()));
                        any_widen = true;
                      }
                      elems.push_back(e);
                    }
                    if (any_widen) {
                      SType widened = out_->make_tuple_ty(std::move(elems));
                      widened.struct_name_id = result_ty.struct_name_id;
                      result_ty = widened;
                    }
                  }
                }
                if (result_ty.k != SKind::Unit)
                  slot = emit_alloca(result_ty);
              }
              if (slot != kInvalidValue) {
                vk = coerce(vk, result_ty);
                emit_store(slot, vk, result_ty);
              }
              emit_br(bb_join);
              if (!last)
                emit_label(bb_next);
            }
            emit_label(bb_join);
            if (slot != kInvalidValue)
              return emit_load(slot, result_ty);
            return kInvalidValue;
          }
        }
        // Build a list of expected SIR types from the callee's
        // declared signature. We push these as the expected type
        // around each lower_expr so StructLit args can pick up the
        // right struct_name_id (otherwise the call-driven spec gets
        // an anonymous tuple key and field accesses in the spec body
        // can't find the struct registry).
        std::vector<SType> expected_param_tys;
        {
          auto git = prog_.globals.find(callee_fd->name.id);
          if (git != prog_.globals.end() && git->second &&
              git->second->kind == TypeKind::Fn) {
            const Type *fnt = git->second;
            for (u32 i = 0; i < fnt->n_children; i++) {
              const Type *cty = fnt->children[i];
              SType pty = lower_type_into(out_, cty);
              // For polymorphic-width Bits (\`bits('n)\` with no
              // concrete width on the source TypeNode), don't push
              // the i64-default-widened version as the expected
              // type — it would force every BitsLit arg up to
              // bits(64) and break specialization on the natural
              // literal width.
              if (cty && cty->kind == TypeKind::Bits && cty->width == 0) {
                pty = st(SKind::Unit); // sentinel: no expected
              }
              expected_param_tys.push_back(pty);
            }
          }
        }
        std::vector<ValueId> args;
        std::vector<SType> arg_tys;
        for (u32 i = 0; i < e->n_children; i++) {
          bool pushed = false;
          if (i < expected_param_tys.size()) {
            expected_ty_stack_.push_back(expected_param_tys[i]);
            pushed = true;
          }
          ValueId v = lower_expr(e->children[i]);
          if (pushed)
            expected_ty_stack_.pop_back();
          SType vt = value_ty_for(v);
          if (vt.k == SKind::Unit) {
            // Substitute a placeholder i64 zero to keep the LLVM
            // call's argument type valid.
            v = emit_const_int(0);
            vt = st(SKind::FInt, 64);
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
          args.push_back(v);
          arg_tys.push_back(vt);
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
          auto sit = prog_.fn_signature_node.find(callee_fd->name.id);
          const TypeNode *fn_tn =
              (sit != prog_.fn_signature_node.end()) ? sit->second : nullptr;
          if (fn_tn && fn_tn->kind == TypeNodeKind::Fn && fn_tn->result) {
            auto sig_pi = [&](u32 i) -> const TypeNode * {
              if (fn_tn->n_children == 1 && fn_tn->children[0] &&
                  fn_tn->children[0]->kind == TypeNodeKind::Tuple) {
                const TypeNode *t = fn_tn->children[0];
                return i < t->n_children ? t->children[i] : nullptr;
              }
              return i < fn_tn->n_children ? fn_tn->children[i] : nullptr;
            };
            std::unordered_map<u32, i64> saved = typevar_bindings_;
            typevar_bindings_.clear();
            bool any_bound = false;
            // Count source params (including implicits) so we can
            // tell whether the call site is passing the implicits
            // explicitly (`to_bits_truncate(3, x)`) or letting
            // them be derived from a typed arg (`to_bits_truncate(x)`
            // where x : bits(3)).
            u32 source_n = 0;
            for (u32 k = 0; sig_pi(k); k++)
              source_n++;
            u32 implicit_off = 0;
            if (e->n_children < source_n) {
              // Implicits are stripped from the call args; skip
              // them when matching args to source params.
              while (implicit_off < source_n) {
                const TypeNode *pk = sig_pi(implicit_off);
                if (!pk || pk->kind != TypeNodeKind::Implicit)
                  break;
                implicit_off++;
              }
            }
            for (u32 i = 0; i < e->n_children; i++) {
              const TypeNode *pt = sig_pi(i + implicit_off);
              Expr *arg_e = e->children[i];
              if (!pt)
                continue;
              // Source 1: int literal arg paired with `int('n)`
              // (or `atom('n)` / `range('n)`).
              if (arg_e && arg_e->kind == ExprKind::IntLit &&
                  (pt->kind == TypeNodeKind::IntLit ||
                   pt->kind == TypeNodeKind::Atom ||
                   pt->kind == TypeNodeKind::Range) &&
                  pt->width_nexp && pt->width_nexp->kind == NExpKind::Var &&
                  pt->width_nexp->name.valid()) {
                typevar_bindings_[pt->width_nexp->name.id] = arg_e->int_val;
                any_bound = true;
              }
              // Source 2: explicit value supplied for an implicit('n)
              // parameter — `to_bits_truncate(3, x)`.
              if (arg_e && arg_e->kind == ExprKind::IntLit &&
                  pt->kind == TypeNodeKind::Implicit && pt->width_nexp &&
                  pt->width_nexp->kind == NExpKind::Var &&
                  pt->width_nexp->name.valid()) {
                typevar_bindings_[pt->width_nexp->name.id] = arg_e->int_val;
                any_bound = true;
              }
              // Source 3: bits('n) param with FBits-typed arg.
              if (pt->kind == TypeNodeKind::Bits && pt->width_nexp &&
                  pt->width_nexp->kind == NExpKind::Var &&
                  pt->width_nexp->name.valid() && i < arg_tys.size() &&
                  arg_tys[i].k == SKind::FBits && arg_tys[i].width > 0) {
                typevar_bindings_[pt->width_nexp->name.id] = arg_tys[i].width;
                any_bound = true;
              }
            }
            // Source 4: bind a still-unbound return-typevar from the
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
            if (!expected_ty_stack_.empty()) {
              const SType &ext = expected_ty_stack_.back();
              const TypeNode *rt0 = fn_tn->result;
              if (ext.k == SKind::FBits && ext.width > 0 && rt0 &&
                  rt0->kind == TypeNodeKind::Bits && rt0->width_nexp &&
                  rt0->width_nexp->kind == NExpKind::Var &&
                  rt0->width_nexp->name.valid()) {
                u32 tv = rt0->width_nexp->name.id;
                if (typevar_bindings_.find(tv) == typevar_bindings_.end()) {
                  typevar_bindings_[tv] = i64(ext.width);
                  any_bound = true;
                }
              }
            }
            if (any_bound) {
              // Evaluate the return type. Two shapes:
              //   * Bits(width_nexp) -> FBits(w)
              //   * Tuple(...) -> Tuple of evaluated elements
              const TypeNode *rt = fn_tn->result;
              auto eval_one = [&](const TypeNode *tn, SType *out_st) -> bool {
                if (!tn)
                  return false;
                if (tn->kind == TypeNodeKind::Bool) {
                  *out_st = st(SKind::Bool);
                  return true;
                }
                if (tn->kind == TypeNodeKind::Bits && tn->width_nexp) {
                  i64 w = 0;
                  if (eval_nexp(tn->width_nexp, &w) && w > 0 && w <= 4096) {
                    *out_st = st(SKind::FBits, u32(w));
                    return true;
                  }
                  return false;
                }
                if (tn->kind == TypeNodeKind::Bits && tn->bits_width) {
                  *out_st = st(SKind::FBits, u32(tn->bits_width));
                  return true;
                }
                return false;
              };
              if (rt->kind == TypeNodeKind::Bits && rt->width_nexp) {
                SType w_ty;
                if (eval_one(rt, &w_ty)) {
                  lit_ret_ty = w_ty;
                  has_lit_ret = true;
                  ret_suffix = "$R" + std::to_string(w_ty.width);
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
                    append_mangle(ret_suffix, e);
                    ret_suffix += "_";
                  }
                  if (!ret_suffix.empty() && ret_suffix.back() == '_')
                    ret_suffix.pop_back();
                }
              }
            }
            typevar_bindings_ = std::move(saved);
          }
        }
        // Compute the spec key, look up or queue the spec.
        std::string key = spec_key(callee_fd->name.id, arg_tys);
        if (has_lit_ret) {
          key += "|" + ret_suffix;
        }
        auto cit = spec_cache_.find(key);
        std::string mangled;
        SType ret_ty = st(SKind::Unit);
        if (cit != spec_cache_.end()) {
          mangled = cit->second;
          auto rit = spec_return_ty_.find(mangled);
          if (rit != spec_return_ty_.end())
            ret_ty = rit->second;
        } else {
          // Determine the return type. Try, in order:
          //   1. Declared concrete return type from the signature
          //   2. Sema-inferred type on the call expression
          //   3. Body-shape inference from the function body
          auto git = prog_.globals.find(callee_fd->name.id);
          // Use the declared return type ONLY if it's fully concrete.
          // For polymorphic returns (Bits with no width = typevar)
          // fall through to body inference, which will see the
          // call-site arg types and produce the right specialization
          // width.
          bool decl_concrete = false;
          if (git != prog_.globals.end() && git->second &&
              git->second->kind == TypeKind::Fn && git->second->result &&
              git->second->result->kind != TypeKind::Unknown) {
            const Type *rt = git->second->result;
            decl_concrete = !(rt->kind == TypeKind::Bits && rt->width == 0);
          }
          // The sema-stored expression type is also concrete only if
          // it isn't a polymorphic-width Bits.
          bool sema_concrete = false;
          if (e->type) {
            const Type *st = static_cast<Type *>(e->type);
            if (st->kind != TypeKind::Unknown &&
                !(st->kind == TypeKind::Bits && st->width == 0)) {
              sema_concrete = true;
            }
          }
          if (decl_concrete) {
            ret_ty = lower_type_into(out_, git->second->result);
          } else if (sema_concrete) {
            ret_ty = lower_type_into(out_, static_cast<Type *>(e->type));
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
          mangled = mangle_spec(base, arg_tys);
          // Append the evaluated literal return type so distinct
          // call-site return shapes get distinct mangled names.
          // Without this, fetch(1)'s spec (return bits(8)) and
          // fetch(2)'s spec (return bits(16)) would both be
          // `@fetch$i64` and collide at link time.
          if (has_lit_ret) {
            mangled += ret_suffix;
          }
          enqueue_spec(callee_fd, arg_tys, ret_ty, mangled);
          // enqueue_spec wraps may-throw return types to
          // {T, payload, status}. Re-read so the local matches
          // what the eventual specialization actually returns.
          auto rit2 = spec_return_ty_.find(mangled);
          if (rit2 != spec_return_ty_.end())
            ret_ty = rit2->second;
        }
        ValueId call_result = emit_call(mangled, ret_ty, std::move(args));
        // If the callee may throw, ret_ty is the wrapped
        // {T, payload, status} tuple. Extract the user value, test
        // the status field, and on a non-zero status either:
        //   - propagate to the nearest enclosing `try` handler by
        //     storing the callee's payload into its alloca and
        //     branching, OR
        //   - inline an error return from the current function with
        //     the same payload.
        if (may_throw_funcs_.count(callee_fd->name.id) &&
            ret_ty.k == SKind::Tuple && ret_ty.n_elems == 3) {
          SType user_ty = ret_ty.elems[0];
          ValueId value = emit_tuple_field(call_result, 0, user_ty);
          ValueId callee_payload =
              emit_tuple_field(call_result, 1, st(SKind::FInt, 64));
          ValueId status =
              emit_tuple_field(call_result, 2, st(SKind::FInt, 64));
          ValueId zero = emit_const_int(0, 64);
          ValueId cond = emit_bool_op(IKind::ICmpNe, status, zero);
          u32 bb_err = cur_->fresh_block();
          u32 bb_cont = cur_->fresh_block();
          emit_cond_br(cond, bb_err, bb_cont);
          emit_label(bb_err);
          if (!exn_landing_stack_.empty()) {
            const ExnLanding &l = exn_landing_stack_.back();
            emit_store(l.payload_slot, callee_payload, st(SKind::FInt, 64));
            emit_br(l.handler_bb);
          } else {
            emit_error_return_inline(callee_payload);
          }
          emit_label(bb_cont);
          return value;
        }
        return call_result;
      }
      // Map Sail names to runtime names for builtins. The print/prerr
      // family is just a "sail_"-prefix rename of the source name.
      Symbol callee;
      if (name == "print_endline" || name == "prerr_endline" ||
          name == "print" || name == "prerr" || name == "print_int") {
        callee = interner_.intern("sail_" + name);
      } else if (name == "print_bits" && e->n_children == 1) {
        // sail_print_bits(zext_to_i64(val), width)
        auto [zarg, wval] = lower_bits_arg_zext_i64(e->children[0]);
        return emit_call("sail_print_bits", st(SKind::Unit), {zarg, wval});
      } else if ((name == "string_of_bits" || name == "BitStr" ||
                  name == "bits_str") &&
                 e->n_children == 1) {
        auto [zarg, wval] = lower_bits_arg_zext_i64(e->children[0]);
        return emit_call("sail_string_of_bits", st(SKind::Str), {zarg, wval});
      } else if (name == "dec_str" && e->n_children == 1) {
        ValueId arg = lower_expr(e->children[0]);
        arg = coerce(arg, st(SKind::FInt, 64));
        return emit_call("sail_dec_str", st(SKind::Str), {arg});
      } else if (name == "hex_str" && e->n_children == 1) {
        ValueId arg = lower_expr(e->children[0]);
        arg = coerce(arg, st(SKind::FInt, 64));
        return emit_call("sail_hex_str", st(SKind::Str), {arg});
      } else if ((name == "concat_str" || name == "string_append") &&
                 e->n_children == 2) {
        // Both Sail prelude aliases for string concatenation
        // route through the runtime sail_string_concat helper.
        ValueId a = lower_expr(e->children[0]);
        ValueId b = lower_expr(e->children[1]);
        return emit_call("sail_string_concat", st(SKind::Str), {a, b});
      } else
        callee = e->name;

      std::vector<ValueId> args;
      for (u32 i = 0; i < e->n_children; i++)
        args.push_back(lower_expr(e->children[i]));
      // Prefer the callee's declared signature for the result type;
      // fall back to sema's inferred expression type. The signature is
      // authoritative because sema's permissive elaborator may not have
      // resolved every operator/builtin. Use lower_type_into so tuple
      // returns get a proper SType::Tuple instead of degrading to Unit.
      SType ret_ty = st(SKind::Unit);
      auto git = prog_.globals.find(e->name.id);
      if (git != prog_.globals.end() && git->second &&
          git->second->kind == TypeKind::Fn) {
        ret_ty = lower_type_into(out_, git->second->result);
      } else if (e->type) {
        ret_ty = lower_type_into(out_, static_cast<Type *>(e->type));
      }
      return emit_call(callee, ret_ty, std::move(args));
    }
    case ExprKind::Let: {
      // bool_val is set by the parser to mark `var` (mutable) bindings.
      bool is_var = e->bool_val;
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
          annotated_ty = st(SKind::FInt, 64);
          break;
        case TypeNodeKind::Bool:
          annotated_ty = st(SKind::Bool);
          break;
        case TypeNodeKind::Named: {
          // Struct / union annotation. Pulling the lowered SIR type
          // lets a StructLit on the rhs see the right expected type
          // and pick the right field set, instead of inheriting the
          // outer expression's expected type and silently filling
          // the wrong fields. Done inline (no general helper needed)
          // because the only forms we care about here are direct
          // struct/union name references.
          if (let_ty->name.valid()) {
            auto sit = prog_.structs.find(let_ty->name.id);
            if (sit != prog_.structs.end()) {
              std::vector<SType> elems;
              for (Type *ft : sit->second.field_types)
                elems.push_back(lower_type_into(out_, ft));
              SType st_t = out_->make_tuple_ty(std::move(elems));
              st_t.struct_name_id = let_ty->name.id;
              annotated_ty = st_t;
            } else if (prog_.unions.find(let_ty->name.id) !=
                       prog_.unions.end()) {
              annotated_ty = out_->make_union_ty(let_ty->name.id);
            }
          }
          break;
        }
        default:
          break;
        }
      }
      if (pat && pat->kind == PatKind::Typed && pat->inner) {
        pat = pat->inner;
      }
      // Push the annotated type as expected so a literal initializer
      // (e.g. 0xff for bits(8)) gets coerced to the declared width
      // instead of inheriting whatever the literal's default width is.
      bool pushed_expected = false;
      if (annotated_ty.k != SKind::Unit) {
        expected_ty_stack_.push_back(annotated_ty);
        pushed_expected = true;
      }
      ValueId v = lower_expr(e->value);
      if (pushed_expected)
        expected_ty_stack_.pop_back();
      // Capture refined-set int information for the bound name. Used
      // by Call lowering's case-split-on-bounded-set rewrite for
      // patterns like `let os = opsize(pfx); fetch(os / 8)`. We read
      // the set values straight off the callee's val spec TypeNode.
      std::vector<i64> bind_set;
      if (e->value && e->value->kind == ExprKind::Call) {
        auto sit = prog_.fn_signature_node.find(e->value->name.id);
        if (sit != prog_.fn_signature_node.end() && sit->second &&
            sit->second->kind == TypeNodeKind::Fn && sit->second->result) {
          const TypeNode *rt = sit->second->result;
          if (rt->kind == TypeNodeKind::Set && rt->set_vals) {
            for (u32 si = 0; si < rt->n_set; si++)
              bind_set.push_back(rt->set_vals[si]);
          }
        }
      }
      if (pat && pat->kind == PatKind::Var && pat->name.valid()) {
        if (is_var) {
          SType vty =
              annotated_ty.k != SKind::Unit ? annotated_ty : value_ty_for(v);
          ValueId v2 = coerce(v, vty);
          ValueId slot = emit_alloca(vty);
          emit_store(slot, v2, vty);
          mutables_[pat->name.id] = {slot, vty};
          locals_[pat->name.id] = slot;
        } else {
          // Immutable let. If there's a type annotation, coerce the
          // value to the declared type so subsequent reads see the
          // right SIR width.
          if (annotated_ty.k != SKind::Unit) {
            v = coerce(v, annotated_ty);
          }
          locals_[pat->name.id] = v;
          if (!bind_set.empty())
            int_var_set_[pat->name.id] = std::move(bind_set);
        }
      } else if (e->pat && e->pat->kind == PatKind::Tuple) {
        // let (a, b, ...) = e — extract each element by index.
        SType vty = value_ty_for(v);
        for (u32 i = 0; i < e->pat->n_children; i++) {
          Pattern *cp = e->pat->children[i];
          if (!cp || !cp->name.valid())
            continue;
          SType ety = (vty.k == SKind::Tuple && i < vty.n_elems)
                          ? vty.elems[i]
                          : st(SKind::FInt, 64);
          locals_[cp->name.id] = emit_tuple_field(v, i, ety);
        }
      }
      if (e->body)
        return lower_expr(e->body);
      return kInvalidValue;
    }
    case ExprKind::Return: {
      ValueId v = e->value ? lower_expr(e->value) : kInvalidValue;
      // If the current function may throw, its return type was
      // wrapped to {T, payload, status} by enqueue_spec. A bare
      // `return X` means a *successful* return, so wrap X in
      // {X, 0, 0} the same way build_specialization's success
      // path does for the body's tail expression. Without this
      // wrap, the early return inside an if-then arm of a
      // may_throw function (e.g. sail-x86's modrm_rm:
      //   if asize == 16 then { return modrm_rm_16(...) };
      // ) emitted `ret <user_ty>` into a function whose LLVM
      // signature is `{user_ty, i64, i64}` — the type mismatch
      // collapsed to `ret undef` and every modrm decode came back
      // as a zero union.
      bool may_throw =
          cur_user_ret_ty_.k != SKind::Unit ||
          (cur_->return_ty.k == SKind::Tuple && cur_->return_ty.n_elems == 3);
      if (may_throw && cur_->return_ty.k == SKind::Tuple &&
          cur_->return_ty.n_elems == 3) {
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
      ValueId rhs = lower_expr(e->value);
      if (lhs && lhs->kind == ExprKind::Var) {
        auto mit = mutables_.find(lhs->name.id);
        if (mit != mutables_.end()) {
          emit_store(mit->second.slot, rhs, mit->second.ty);
        } else if (prog_.registers.find(lhs->name.id) !=
                   prog_.registers.end()) {
          // Register write: emit RegStore instruction. Coerce the
          // value to the register's declared type. If the value is
          // Unit (couldn't infer a real type), substitute a zero of
          // the register's type so we don't end up with an LLVM
          // `store void` which is illegal.
          SType rty = lower_type_into(out_, prog_.registers.at(lhs->name.id));
          if (rty.k == SKind::Unit)
            rty = st(SKind::FInt, 64);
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
        auto bf_it = prog_.bitfield_field.find(lhs->name.id);
        if (bf_it != prog_.bitfield_field.end()) {
          VarSink sink = load_var_sink(lhs->value->name.id);
          if (!sink.ok)
            return kInvalidValue;
          ValueId base_val = sink.value;
          SType base_ty = sink.ty;
          if (base_ty.k != SKind::FBits)
            return kInvalidValue;
          i32 hi, lo;
          u32 total_w;
          std::tie(hi, lo, total_w) = bf_it->second;
          (void)total_w;
          ValueId merged = splice_bits(base_val, base_ty, rhs, lo, hi);
          store_var_sink(sink, merged, base_ty);
          return kInvalidValue;
        }
      }
      // General Field LHS chain: any Field whose receiver is itself
      // a Field or an Index. Delegate to update_field_chain which
      // walks the chain, builds new values at every level, and
      // writes the outermost result to the root Var.
      if (lhs && lhs->kind == ExprKind::Field && lhs->value &&
          (lhs->value->kind == ExprKind::Field ||
           lhs->value->kind == ExprKind::Index)) {
        return update_field_chain(lhs, rhs);
      }
      // Field assignment: x.f = rhs. Currently only supports a Var
      // base that is either a register, a mutable local, or an
      // immutable local rebound to the updated value. Lowers to
      // load + insertvalue + store.
      if (lhs && lhs->kind == ExprKind::Field && lhs->value &&
          lhs->value->kind == ExprKind::Var) {
        u32 field_name_id = lhs->name.id;
        // Resolve the base value and its tuple type, plus a writeback
        // closure that stores an updated tuple value back to wherever
        // the base lives.
        VarSink sink = load_var_sink(lhs->value->name.id);
        if (!sink.ok)
          return kInvalidValue;
        ValueId base_val = sink.value;
        SType base_ty = sink.ty;
        if (base_ty.k != SKind::Tuple || base_ty.struct_name_id == 0) {
          return kInvalidValue;
        }
        auto si_it = prog_.structs.find(base_ty.struct_name_id);
        if (si_it == prog_.structs.end())
          return kInvalidValue;
        const StructInfo &si = si_it->second;
        auto fi = si.field_index.find(field_name_id);
        if (fi == si.field_index.end())
          return kInvalidValue;
        u32 fidx = fi->second;
        // Extract every field, override the one being assigned.
        std::vector<ValueId> vals(si.field_names.size(), kInvalidValue);
        std::vector<SType> elem_tys;
        for (u32 i = 0; i < si.field_names.size(); i++) {
          SType ety =
              (i < base_ty.n_elems) ? base_ty.elems[i] : st(SKind::FInt, 64);
          vals[i] = emit_tuple_field(base_val, i, ety);
          elem_tys.push_back(ety);
        }
        SType field_ty = elem_tys[fidx];
        ValueId new_val = coerce(rhs, field_ty);
        vals[fidx] = new_val;
        SType tt = out_->make_tuple_ty(elem_tys);
        tt.struct_name_id = base_ty.struct_name_id;
        ValueId updated = emit_op(IKind::MakeTuple, tt, vals);
        // Write back. For Imm sinks this rebinds the local to the
        // updated value, matching Sail's let-bound semantics for
        // in-place updates.
        store_var_sink(sink, updated, tt);
        return kInvalidValue;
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
      // Index assignment with a non-Var base: x[i][j] = rhs,
      // s.field[i] = rhs, etc. Generalised path that hands the
      // computation off to update_field_chain. The base may be
      // Field, another Index, etc.
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind != ExprKind::Var && lhs->idx_lo && !lhs->idx_hi) {
        ValueId base_v = lower_expr(lhs->value);
        SType base_t = value_ty_for(base_v);
        if (base_t.k == SKind::Vector) {
          ValueId updated = emit_vec_update(base_v, base_t, lhs->idx_lo, rhs);
          return update_field_chain(lhs->value, updated);
        }
      }
      // Field-of-Index assignment: x.field[i] = rhs. Read the
      // current vector value via lowering the Field receiver,
      // build a VecUpdate, then write back via update_field_chain.
      if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
          lhs->value->kind == ExprKind::Field && lhs->idx_lo && !lhs->idx_hi) {
        ValueId vec_v = lower_expr(lhs->value);
        SType vec_ty = value_ty_for(vec_v);
        if (vec_ty.k == SKind::Vector) {
          ValueId updated = emit_vec_update(vec_v, vec_ty, lhs->idx_lo, rhs);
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
        if (prog_.registers.find(bid) != prog_.registers.end()) {
          SType bt = lower_type_into(out_, prog_.registers.at(bid));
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
          lhs->value->kind == ExprKind::Index && lhs->idx_lo &&
          lhs->idx_lo->kind == ExprKind::IntLit) {
        ValueId base_val = lower_expr(lhs->value);
        SType base_ty = value_ty_for(base_val);
        i64 hi, lo;
        if (base_ty.k == SKind::FBits &&
            parse_slice_bounds(lhs->idx_lo, lhs->idx_hi, &hi, &lo) && lo >= 0 &&
            hi >= lo && hi < i64(base_ty.width)) {
          ValueId merged = splice_bits(base_val, base_ty, rhs, lo, hi);
          return update_field_chain(lhs->value, merged);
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
      // Setter-form assignment: f(args...) = rhs becomes a call
      // f(args..., rhs). Used by Sail to desugar overloaded
      // setters; sail-x86 uses it heavily for `v(reg) = ...`
      // (where v is an overload set whose setter alternative
      // takes the additional rhs arg).
      if (lhs && lhs->kind == ExprKind::Call) {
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
        Symbol callee_name = lhs->name;
        {
          auto oit = prog_.overloads.find(lhs->name.id);
          if (oit != prog_.overloads.end()) {
            u32 want_arity = lhs->n_children + 1;
            // Lower the lhs args once so we can read their SIR
            // types for the param-match comparison. Value numbering
            // keeps the lowering dup-free.
            std::vector<SType> lhs_arg_tys;
            lhs_arg_tys.reserve(lhs->n_children);
            for (u32 ci = 0; ci < lhs->n_children; ci++) {
              ValueId av = lower_expr(lhs->children[ci]);
              lhs_arg_tys.push_back(value_ty_for(av));
            }
            for (u32 alt_id : oit->second) {
              auto fit = prog_.globals.find(alt_id);
              if (fit == prog_.globals.end() || !fit->second ||
                  fit->second->kind != TypeKind::Fn)
                continue;
              const Type *fn = fit->second;
              auto fdit = funcs_by_name_.find(alt_id);
              u32 src_n = (fdit != funcs_by_name_.end())
                              ? fdit->second->n_params
                              : fn->n_children;
              u32 implicit_n = 0;
              const TypeNode *first_non_implicit_tn = nullptr;
              {
                auto sit = prog_.fn_signature_node.find(alt_id);
                if (sit != prog_.fn_signature_node.end() && sit->second &&
                    sit->second->kind == TypeNodeKind::Fn &&
                    sit->second->n_children == 1 && sit->second->children[0] &&
                    sit->second->children[0]->kind == TypeNodeKind::Tuple) {
                  const TypeNode *tup = sit->second->children[0];
                  for (u32 k = 0; k < tup->n_children && tup->children[k];
                       k++) {
                    if (tup->children[k]->kind == TypeNodeKind::Implicit) {
                      implicit_n++;
                    } else if (!first_non_implicit_tn) {
                      first_non_implicit_tn = tup->children[k];
                    }
                  }
                }
              }
              // Two valid arity shapes:
              //   * implicit elided: src_n - implicit_n == want_arity
              //   * implicit explicit: src_n              == want_arity
              // The latter shows up in sail-x86 as
              //   v(os, dest) = result      (3 explicit args incl 'os)
              // where the implicit('os) is being supplied as a regular
              // first arg.
              bool elided_match = (src_n - implicit_n) == want_arity;
              bool explicit_match = src_n == want_arity;
              if (!elided_match && !explicit_match)
                continue;
              if (!fn->result || fn->result->kind != TypeKind::Unit)
                continue;
              // Walk all lhs args and compare each against the
              // corresponding source param (skipping leading
              // implicit params in the elided shape). The match
              // succeeds if every arg's SIR type structurally
              // matches the param. Without this, an overload set
              // like sail-x86's
              //   overload v = {read_gpr, write_gpr,
              //                 read_gpr_ref, write_gpr_ref,
              //                 read_memref_val, write_memref_val,
              //                 read_rm_val, write_rm_val}
              // routes `v(os, dest) = result` (where dest is an RM
              // Union) to write_gpr because both share an int
              // first arg (the explicit os) and write_gpr appears
              // first — but write_gpr expects an int gpr_idx as
              // its second source param, while write_rm_val
              // expects an RM Union. Comparing every arg picks
              // write_rm_val correctly.
              const Type *fnt = fit->second;
              auto src_param_at = [&](u32 i) -> const Type * {
                if (fnt && fnt->n_children == 1 && fnt->children[0] &&
                    fnt->children[0]->kind == TypeKind::Tuple) {
                  const Type *tup = fnt->children[0];
                  return i < tup->n_children ? tup->children[i] : nullptr;
                }
                return (fnt && i < fnt->n_children) ? fnt->children[i]
                                                    : nullptr;
              };
              bool param_matches = true;
              for (u32 ai = 0; ai < lhs_arg_tys.size(); ai++) {
                u32 pi = elided_match ? (implicit_n + ai) : ai;
                const Type *pt = src_param_at(pi);
                if (!pt) {
                  param_matches = false;
                  break;
                }
                SType pty = lower_type_into(out_, pt);
                bool src_bits_polymorphic =
                    pt->kind == TypeKind::Bits && pt->width == 0;
                const SType &aty = lhs_arg_tys[ai];
                if (pty.k == SKind::Unit) {
                  // Unknown declared type — accept.
                  continue;
                }
                if (pty.k != aty.k) {
                  param_matches = false;
                  break;
                }
                if (!src_bits_polymorphic &&
                    (pty.k == SKind::FBits || pty.k == SKind::FInt) &&
                    pty.width != 0 && aty.width != 0 &&
                    pty.width != aty.width) {
                  param_matches = false;
                  break;
                }
                if (pty.k == SKind::Tuple && pty.struct_name_id != 0 &&
                    aty.struct_name_id != 0 &&
                    pty.struct_name_id != aty.struct_name_id) {
                  param_matches = false;
                  break;
                }
                if (pty.k == SKind::Union &&
                    pty.struct_name_id != aty.struct_name_id) {
                  param_matches = false;
                  break;
                }
              }
              if (!param_matches)
                continue;
              (void)first_non_implicit_tn;
              callee_name = Symbol{alt_id};
              break;
            }
          }
        }
        // Synthesize a new Expr* for the setter call. The Expr
        // nodes leak (parser arena would be cleaner, but the SIR
        // builder doesn't own one) — fine, lowering is one-shot.
        static thread_local u64 setter_seq = 0;
        Symbol rhs_sym =
            interner_.intern(std::format("$setter_rhs_{}", ++setter_seq));
        locals_[rhs_sym.id] = rhs;
        u32 old_n = lhs->n_children;
        Expr **new_args = new Expr *[old_n + 1];
        for (u32 i = 0; i < old_n; i++)
          new_args[i] = lhs->children[i];
        Expr *rhs_var = new Expr();
        rhs_var->kind = ExprKind::Var;
        rhs_var->name = rhs_sym;
        rhs_var->range = lhs->range;
        new_args[old_n] = rhs_var;
        Expr *call = new Expr();
        call->kind = ExprKind::Call;
        call->name = callee_name;
        call->n_children = old_n + 1;
        call->children = new_args;
        call->range = e->range;
        (void)lower_expr(call);
        return kInvalidValue;
      }
      return kInvalidValue;
    }
    case ExprKind::Tuple: {
      std::vector<ValueId> vals;
      std::vector<SType> elem_tys;
      for (u32 i = 0; i < e->n_children; i++) {
        ValueId v = lower_expr(e->children[i]);
        vals.push_back(v);
        elem_tys.push_back(value_ty_for(v));
      }
      SType tt = out_->make_tuple_ty(elem_tys);
      return emit_op(IKind::MakeTuple, tt, vals);
    }
    case ExprKind::Vector: {
      // [e1, e2, ...] vector literal — produces a fixed-size vector.
      std::vector<ValueId> vals;
      SType ety = st(SKind::FInt, 64);
      for (u32 i = 0; i < e->n_children; i++) {
        ValueId v = lower_expr(e->children[i]);
        vals.push_back(v);
        if (i == 0)
          ety = value_ty_for(v);
      }
      // Build an SType::Vector of the right element type.
      std::vector<SType> elems_for_pool;
      elems_for_pool.push_back(ety);
      SType helper = out_->make_tuple_ty(std::move(elems_for_pool));
      SType vt;
      vt.k = SKind::Vector;
      vt.width = e->n_children;
      vt.elems = helper.elems;
      vt.n_elems = 1;
      return emit_op(IKind::VecLit, vt, vals);
    }
    case ExprKind::StructLit: {
      // Use the surrounding expected type to find the struct, so the
      // field order matches the declaration regardless of source order.
      u32 struct_id = 0;
      if (!expected_ty_stack_.empty() &&
          expected_ty_stack_.back().k == SKind::Tuple) {
        struct_id = expected_ty_stack_.back().struct_name_id;
      }
      const StructInfo *si = nullptr;
      if (struct_id != 0) {
        auto it = prog_.structs.find(struct_id);
        if (it != prog_.structs.end())
          si = &it->second;
      }
      // No surrounding expected type — try to identify the struct by
      // its field set. Match the first registered struct whose field
      // names exactly match (as a set) the literal's field names.
      if (!si) {
        for (const auto &kv : prog_.structs) {
          const StructInfo &cand = kv.second;
          if (cand.field_names.size() != e->n_fields)
            continue;
          bool all_in = true;
          for (u32 i = 0; i < e->n_fields; i++) {
            if (cand.field_index.find(e->fields[i].name.id) ==
                cand.field_index.end()) {
              all_in = false;
              break;
            }
          }
          if (all_in) {
            struct_id = kv.first;
            si = &cand;
            break;
          }
        }
      }
      if (!si) {
        // Fall back: build an anonymous tuple in source order.
        std::vector<ValueId> vals;
        std::vector<SType> elem_tys;
        for (u32 i = 0; i < e->n_fields; i++) {
          ValueId v = lower_expr(e->fields[i].value);
          vals.push_back(v);
          elem_tys.push_back(value_ty_for(v));
        }
        SType tt = out_->make_tuple_ty(elem_tys);
        return emit_op(IKind::MakeTuple, tt, vals);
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
        bool pushed_inner = false;
        if (expected.k != SKind::Unit) {
          expected_ty_stack_.push_back(expected);
          pushed_inner = true;
        }
        vals[fidx] = lower_expr(e->fields[i].value);
        if (pushed_inner)
          expected_ty_stack_.pop_back();
      }
      // Fill missing fields and coerce each one to the field's LLVM
      // type so insertvalue gets matching widths.
      std::vector<SType> elem_tys;
      for (size_t i = 0; i < si->field_types.size(); i++) {
        SType etyp = lower_type_into(out_, si->field_types[i]);
        if (etyp.k == SKind::Unit)
          etyp = st(SKind::FInt, 64);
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
      //   - At function level: build {zero, payload, 1} and Ret.
      // Inference guarantees one of the two cases applies.
      ValueId payload;
      if (e->value) {
        payload = lower_expr(e->value);
        payload = coerce(payload, st(SKind::FInt, 64));
      } else {
        payload = emit_const_int(0, 64);
      }
      if (!exn_landing_stack_.empty()) {
        const ExnLanding &l = exn_landing_stack_.back();
        emit_store(l.payload_slot, payload, st(SKind::FInt, 64));
        emit_br(l.handler_bb);
      } else {
        emit_error_return_inline(payload);
      }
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
      // mem2reg phis it later. Result type comes from sema's
      // elaborated e->type when present, else from a body-shape
      // inference walk, else from the surrounding expected type;
      // mirrors the If / Match handlers below.
      Type *eat = static_cast<Type *>(e->type);
      SType result_ty = lower_type_into(out_, eat);
      if (result_ty.k == SKind::Unit) {
        SType inferred = infer_expr_type(e->body);
        if (inferred.k != SKind::Unit)
          result_ty = inferred;
      }
      if (result_ty.k == SKind::Unit && !expected_ty_stack_.empty() &&
          expected_ty_stack_.back().k != SKind::Unit) {
        result_ty = expected_ty_stack_.back();
      }
      ValueId result_slot = kInvalidValue;
      if (result_ty.k != SKind::Unit)
        result_slot = emit_alloca(result_ty);

      u32 bb_handler = cur_->fresh_block();
      u32 bb_join = cur_->fresh_block();
      exn_landing_stack_.push_back({bb_handler, payload_slot});
      ValueId bv = lower_expr(e->body);
      exn_landing_stack_.pop_back();
      if (result_slot != kInvalidValue && bv != kInvalidValue) {
        bv = coerce(bv, result_ty);
        emit_store(result_slot, bv, result_ty);
      }
      emit_br(bb_join);
      // Catch handler block: load the payload, bind catch-pattern
      // variables to it, run the (first) catch arm. Multi-arm
      // dispatch is a follow-up; today's single test uses `_ =>`.
      emit_label(bb_handler);
      ValueId payload = emit_load(payload_slot, st(SKind::FInt, 64));
      for (u32 i = 0; i < e->n_arms; i++) {
        MatchArm *a = &e->arms[i];
        if (a->pat) {
          bind_pattern_locals(a->pat, payload, st(SKind::FInt, 64));
        }
      }
      if (e->n_arms > 0 && e->arms[0].body) {
        ValueId av = lower_expr(e->arms[0].body);
        if (result_slot != kInvalidValue && av != kInvalidValue) {
          av = coerce(av, result_ty);
          emit_store(result_slot, av, result_ty);
        }
      }
      emit_br(bb_join);
      emit_label(bb_join);
      if (result_slot != kInvalidValue)
        return emit_load(result_slot, result_ty);
      return bv;
    }
    case ExprKind::StructUpdate: {
      // { base with f = v, ... } — copy base, override the named fields.
      ValueId base = lower_expr(e->value);
      SType bt = value_ty_for(base);
      if (bt.k != SKind::Tuple || bt.struct_name_id == 0) {
        diag_.error(e->range.begin, "struct update on non-struct value");
        return base;
      }
      auto it = prog_.structs.find(bt.struct_name_id);
      if (it == prog_.structs.end())
        return base;
      const StructInfo &si = it->second;
      // Extract every field, override the named ones.
      std::vector<ValueId> vals(si.field_names.size(), kInvalidValue);
      std::vector<SType> elem_tys;
      for (u32 i = 0; i < si.field_names.size(); i++) {
        SType ety = (i < bt.n_elems) ? bt.elems[i] : st(SKind::FInt, 64);
        vals[i] = emit_tuple_field(base, i, ety);
        elem_tys.push_back(ety);
      }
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
      {
        auto bf_it = prog_.bitfield_field.find(e->name.id);
        if (bf_it != prog_.bitfield_field.end()) {
          ValueId v = lower_expr(e->value);
          SType vt = value_ty_for(v);
          if (vt.k == SKind::FBits) {
            i32 hi, lo;
            u32 total_w;
            std::tie(hi, lo, total_w) = bf_it->second;
            u32 result_w = u32(hi - lo + 1);
            ValueId shamt = emit_const_int(i64(lo), vt.width);
            ValueId shifted = emit_op(IKind::LShr, vt, {v, shamt});
            if (result_w < vt.width) {
              return emit_op(IKind::Trunc, st(SKind::FBits, result_w),
                             {shifted});
            }
            return shifted;
          }
        }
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
      auto it = prog_.structs.find(vt.struct_name_id);
      if (it == prog_.structs.end())
        return emit_const_int(0);
      const StructInfo &si = it->second;
      auto fit = si.field_index.find(e->name.id);
      if (fit == si.field_index.end()) {
        // Field not registered for this struct (could be a union or
        // a not-yet-registered field). Degrade to zero.
        return emit_const_int(0);
      }
      u32 idx = fit->second;
      SType ety = (idx < vt.n_elems) ? vt.elems[idx] : st(SKind::FInt, 64);
      return emit_tuple_field(v, idx, ety);
    }
    case ExprKind::Index: {
      // bv[hi..lo] -> trunc((bv >> lo), hi - lo + 1)
      // bv[i]      -> trunc((bv >> i), 1)
      // vector[i]  -> alloca + store + GEP + load
      ValueId v = lower_expr(e->value);
      SType vt = value_ty_for(v);
      if (vt.k == SKind::Vector && e->idx_lo) {
        // Vector access. Element type is vt.elems[0]. The original
        // vector value's type is also needed at emit time; the LLVM
        // emitter looks it up via value_ty_[args[0]].
        ValueId idx = lower_expr(e->idx_lo);
        SType ety =
            (vt.n_elems > 0 && vt.elems) ? vt.elems[0] : st(SKind::FInt, 64);
        return emit_op(IKind::VecAccess, ety, {v, idx});
      }
      // Dynamic single-bit access bv[i] on FBits: lower as
      // trunc((bv >> i) & 1, 1). Used by popcount-style loops.
      if (vt.k == SKind::FBits && e->idx_lo && !e->idx_hi &&
          e->idx_lo->kind != ExprKind::IntLit) {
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
      // Try to evaluate an index expression at compile time. Handles
      // literal IntLits and a small set of patterns over Vars whose
      // int_var_set_ entry is a single value (Implicit('os) params
      // bound by build_specialization). This is what makes
      // `result[(os - 1) .. 0]` and `result[(os * 2 - 1) .. os]`
      // inside sail-x86's exec_mul body fold into literal slice
      // bounds at SIR build time.
      auto eval_const_idx = [&](Expr *idx, i64 *out) -> bool {
        if (!idx)
          return false;
        if (idx->kind == ExprKind::IntLit) {
          *out = idx->int_val;
          return true;
        }
        if (idx->kind == ExprKind::Var) {
          auto vit = int_var_set_.find(idx->name.id);
          if (vit != int_var_set_.end() && vit->second.size() == 1) {
            *out = vit->second[0];
            return true;
          }
          return false;
        }
        if (idx->kind == ExprKind::Call && idx->n_children == 2) {
          std::string opn(interner_.str(idx->name));
          if (opn != "+" && opn != "-" && opn != "*" && opn != "/")
            return false;
          i64 l = 0, r = 0;
          // Recurse — supports (os * 2 - 1).
          // Self-call via std::function lambda.
          auto self = [&](auto &self_ref, Expr *x, i64 *o) -> bool {
            if (!x)
              return false;
            if (x->kind == ExprKind::IntLit) {
              *o = x->int_val;
              return true;
            }
            if (x->kind == ExprKind::Var) {
              auto vit2 = int_var_set_.find(x->name.id);
              if (vit2 != int_var_set_.end() && vit2->second.size() == 1) {
                *o = vit2->second[0];
                return true;
              }
              return false;
            }
            if (x->kind == ExprKind::Call && x->n_children == 2) {
              std::string opn2(interner_.str(x->name));
              if (opn2 != "+" && opn2 != "-" && opn2 != "*" && opn2 != "/")
                return false;
              i64 ll = 0, rr = 0;
              if (!self_ref(self_ref, x->children[0], &ll))
                return false;
              if (!self_ref(self_ref, x->children[1], &rr))
                return false;
              if (opn2 == "+")
                *o = ll + rr;
              else if (opn2 == "-")
                *o = ll - rr;
              else if (opn2 == "*")
                *o = ll * rr;
              else if (opn2 == "/")
                *o = (rr != 0) ? ll / rr : 0;
              return true;
            }
            return false;
          };
          if (!self(self, idx->children[0], &l))
            return false;
          if (!self(self, idx->children[1], &r))
            return false;
          if (opn == "+")
            *out = l + r;
          else if (opn == "-")
            *out = l - r;
          else if (opn == "*")
            *out = l * r;
          else if (opn == "/")
            *out = (r != 0) ? l / r : 0;
          return true;
        }
        return false;
      };
      i64 lo = 0, hi = 0;
      bool ok = false;
      if (e->idx_lo) {
        i64 hi_v = 0;
        if (eval_const_idx(e->idx_lo, &hi_v)) {
          if (e->idx_hi) {
            i64 lo_v = 0;
            if (eval_const_idx(e->idx_hi, &lo_v)) {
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
      if (!ok || vt.k != SKind::FBits)
        return v;
      u32 result_w = u32(hi - lo + 1);
      // Shift right by lo
      ValueId shamt = emit_const_int(lo, vt.width);
      ValueId shifted = emit_op(IKind::LShr, vt, {v, shamt});
      // Truncate to result width
      if (result_w < vt.width) {
        return emit_op(IKind::Trunc, st(SKind::FBits, result_w), {shifted});
      }
      return shifted;
    }
    case ExprKind::Match: {
      // Determine result_ty in stages, mirroring the If handler:
      // 1) sema's elaborated e->type (best when present),
      // 2) walk arm bodies via body inference for a better guess,
      // 3) surrounding expected type only as a last resort.
      Type *eat = static_cast<Type *>(e->type);
      SType result_ty = lower_type_into(out_, eat);
      // Body-shape inference: walk arm bodies until one yields a
      // non-Unit type. We DON'T lower them — that would emit
      // instructions before the scrutinee block.
      if (result_ty.k == SKind::Unit) {
        for (u32 i = 0; i < e->n_arms; i++) {
          if (!e->arms[i].body)
            continue;
          SType arm_t = infer_expr_type(e->arms[i].body);
          if (arm_t.k != SKind::Unit) {
            result_ty = arm_t;
            break;
          }
        }
      }
      // If sema gave us a Tuple result with default-width elements
      // (Bits with width=0 widened to i64) and the surrounding
      // expected type is a more specific Tuple, prefer expected.
      // This is what makes alu_compute's body match return
      // {bits(8), bool} instead of {i64, bool} when the call site
      // already evaluated the polymorphic 'os to 8.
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
      if (!expected_ty_stack_.empty() &&
          expected_ty_stack_.back().k == SKind::Tuple &&
          result_ty.k == SKind::Tuple &&
          result_ty.n_elems == expected_ty_stack_.back().n_elems &&
          tuple_has_default(result_ty) &&
          !tuple_has_default(expected_ty_stack_.back())) {
        result_ty = expected_ty_stack_.back();
      }
      if (result_ty.k == SKind::Unit && !expected_ty_stack_.empty() &&
          expected_ty_stack_.back().k != SKind::Unit) {
        result_ty = expected_ty_stack_.back();
      }
      ValueId scrut = lower_expr(e->body);
      SType scrut_ty = value_ty_for(scrut);
      ValueId slot = kInvalidValue;
      if (result_ty.k != SKind::Unit)
        slot = emit_alloca(result_ty);
      u32 bb_join = cur_->fresh_block();
      // Save locals_ so each arm starts with the same scope and
      // bindings introduced inside one arm don't leak into the
      // next — that would create cross-block SSA references that
      // violate dominance.
      auto saved_locals = locals_;
      for (u32 i = 0; i < e->n_arms; i++) {
        MatchArm *a = &e->arms[i];
        Pattern *p = a->pat;
        if (!p)
          continue;
        locals_ = saved_locals;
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
        ValueId av = lower_expr(a->body);
        if (slot != kInvalidValue && av != kInvalidValue) {
          av = coerce(av, result_ty);
          emit_store(slot, av, result_ty);
        }
        emit_br(bb_join);
        emit_label(bb_next);
      }
      locals_ = saved_locals;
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
      SType ity = st(SKind::FInt, 64);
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
      // Make the loop variable visible inside the body.
      if (e->iter_name.valid()) {
        mutables_[e->iter_name.id] = {slot, ity};
      }
      lower_expr(e->body);
      // Increment / decrement.
      ValueId cur_i = emit_load(slot, ity);
      ValueId next_i =
          emit_op(e->iter_downto ? IKind::Sub : IKind::Add, ity, {cur_i, step});
      emit_store(slot, next_i, ity);
      emit_br(bb_cond);
      emit_label(bb_exit);
      if (e->iter_name.valid())
        mutables_.erase(e->iter_name.id);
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
      Type *eat = static_cast<Type *>(e->type);
      SType result_ty = lower_type_into(out_, eat);
      ValueId cond = lower_expr(e->cond);
      cond = coerce(cond, st(SKind::Bool));
      u32 bb_then = cur_->fresh_block();
      u32 bb_else = cur_->fresh_block();
      u32 bb_join = cur_->fresh_block();
      emit_cond_br(cond, bb_then, bb_else);
      auto saved_locals = locals_;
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
      // If the then-arm yielded a narrow concrete bitvector but the
      // else-arm's static-inferred type is wider — typically because
      // the else-arm calls a polymorphic function whose return width
      // is decided by the spec context — prefer the wider one for the
      // slot. Without this, sail-x86's read_gpr_ref body
      //   if os == 8 then bits(8) else read_gpr(idx)
      // forced every 16/32/64-bit register read down to 8 bits via
      // an i8 slot, and the high bytes were lost.
      if (result_ty.k == SKind::FBits && e->else_e) {
        SType est = infer_expr_type(e->else_e);
        if (est.k == SKind::FBits && est.width > result_ty.width)
          result_ty = est;
      }
      if (result_ty.k == SKind::Unit && !expected_ty_stack_.empty() &&
          expected_ty_stack_.back().k != SKind::Unit) {
        result_ty = expected_ty_stack_.back();
      }
      ValueId slot = kInvalidValue;
      if (result_ty.k != SKind::Unit)
        slot = emit_alloca(result_ty);
      if (slot != kInvalidValue) {
        tv = coerce(tv, result_ty);
        emit_store(slot, tv, result_ty);
      }
      emit_br(bb_join);
      // Else block — restore the pre-then locals so bindings from
      // then don't leak into else (would violate SSA dominance).
      locals_ = saved_locals;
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
      // Restore for the join — neither branch's locals are visible
      // outside the if.
      locals_ = saved_locals;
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
      SType target = st(SKind::FInt, 64);
      if (e->type) {
        target = lower_type_into(out_, static_cast<Type *>(e->type));
      }
      if (target.k == SKind::Unit)
        target = st(SKind::FInt, 64);
      expected_ty_stack_.push_back(target);
      ValueId v = lower_expr(e->value);
      expected_ty_stack_.pop_back();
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

void build_sir(const std::vector<File> &files, const ElaboratedProgram &prog,
               Interner &interner, DiagEngine &diag, SModule *out) {
  (void)files;
  Builder b(prog, interner, diag, out);
  b.build();
}

} // namespace sail
