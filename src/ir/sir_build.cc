// Phase 3 SIR builder.
//
// Walks the elaborated AST and produces SIR. Supports the subset needed
// for arithmetic, control flow, and function calls between user-defined
// Sail functions. Pattern matching, polymorphism, exceptions, and
// bitvector operations beyond fixed widths come later.

#include "ir/sir_build.h"

#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace sail {

namespace {

// Convert a sema Type to an SType. Tuple types need access to the
// SModule's pool to allocate stable element-array storage.
SType lower_type_into(SModule *out, const Type *t) {
  if (!t) return st(SKind::Unit);
  switch (t->kind) {
    case TypeKind::Unit: return st(SKind::Unit);
    case TypeKind::Bool: return st(SKind::Bool);
    case TypeKind::Int: return st(SKind::FInt, 64);
    case TypeKind::String: return st(SKind::Str);
    case TypeKind::Bits:
      return st(SKind::FBits, uint32_t(t->width ? t->width : 64));
    case TypeKind::Tuple: {
      std::vector<SType> elems;
      for (uint32_t i = 0; i < t->n_children; i++)
        elems.push_back(lower_type_into(out, t->children[i]));
      SType st_t = out->make_tuple_ty(std::move(elems));
      st_t.struct_name_id = t->struct_name_id;
      return st_t;
    }
    case TypeKind::Vector: {
      SType s;
      s.k = SKind::Vector;
      s.width = uint32_t(t->width);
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
    default: return st(SKind::Unit);
  }
}

bool is_known_arith_op(const std::string &name) {
  return name == "+" || name == "-" || name == "*" || name == "/" ||
         name == "%" || name == "&" || name == "|" || name == "^" ||
         name == "<<" || name == ">>" || name == ">>>";
}
bool is_known_cmp_op(const std::string &name) {
  return name == "==" || name == "!=" || name == "<" || name == "<=" ||
         name == ">" || name == ">=" || name == "<_s" || name == "<=_s" ||
         name == ">_s" || name == ">=_s" || name == "<_u" || name == "<=_u" ||
         name == ">_u" || name == ">=_u";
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
    for (FunDef *fd : prog_.functions) funcs_by_name_[fd->name.id] = fd;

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
      if (signature_is_concrete(fd)) enqueue_spec_from_signature(fd);
    }
    drain_worklist();
    // If any register declared an initializer, emit a
    // `sail_register_init` function that performs the stores. The
    // C runtime calls this before sail_main(), and a weak no-op
    // definition exists in rt_main.c so it links even if the SIR
    // builder doesn't emit one.
    if (!prog_.register_init.empty()) emit_register_init();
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
      uint32_t reg_id = kv.first;
      Expr *init = kv.second;
      auto rty_it = prog_.registers.find(reg_id);
      if (rty_it == prog_.registers.end()) continue;
      SType rty = lower_type_into(out_, rty_it->second);
      if (rty.k == SKind::Unit) rty = st(SKind::FInt, 64);
      expected_ty_stack_.push_back(rty);
      ValueId v = lower_expr(init);
      expected_ty_stack_.pop_back();
      v = coerce(v, rty);
      SInstr st_;
      st_.k = IKind::RegStore;
      st_.ty = rty;
      st_.args = {v};
      st_.str_val = Symbol{reg_id};
      cur_->instrs.push_back(std::move(st_));
    }
    SInstr ret;
    ret.k = IKind::Ret;
    ret.ty = st(SKind::Unit);
    cur_->instrs.push_back(std::move(ret));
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
    for (uint32_t i = 0; i < fnt->n_children; i++) {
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
  std::unordered_map<uint32_t, ValueId> locals_;

  // Monomorphisation: name id -> FunDef* (for callee lookup).
  std::unordered_map<uint32_t, FunDef *> funcs_by_name_;
  // Set of FunDef name ids whose body can let an exception escape.
  // Computed by compute_may_throw() before we lower any specialization.
  // Functions in this set get their return type rewritten from `T` to
  // `{T, payload, status}` (status: 0=ok, 1=threw; payload is the
  // value passed to `throw`); each call site to such a function gets
  // an inline status check + branch that either propagates the error
  // tuple back or hands the payload to the nearest enclosing catch.
  std::unordered_set<uint32_t> may_throw_funcs_;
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
    uint32_t handler_bb;
    ValueId payload_slot;  // alloca pointer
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
    s += std::to_string(int(p.k));
    s += ":";
    s += std::to_string(p.width);
    if (p.k == SKind::Tuple) {
      s += ":";
      s += std::to_string(p.struct_name_id);
      s += "[";
      for (uint32_t i = 0; i < p.n_elems; i++) {
        if (i) s += ",";
        append_type_key(s, p.elems[i]);
      }
      s += "]";
    } else if (p.k == SKind::Vector) {
      s += "<";
      if (p.n_elems > 0 && p.elems) append_type_key(s, p.elems[0]);
      s += ">";
    } else if (p.k == SKind::Union) {
      // The union name id is the only structural disambiguator we
      // need: variants and their payloads come from the SModule
      // registry, and a single union name maps to exactly one layout.
      s += "U";
      s += std::to_string(p.struct_name_id);
    }
  }

  // Compute a stable string key from a function name + parameter types.
  // Same key => same specialization.
  std::string spec_key(uint32_t name_id, const std::vector<SType> &params) {
    std::string s = std::to_string(name_id);
    for (const SType &p : params) {
      s += "|";
      append_type_key(s, p);
    }
    return s;
  }

  void append_mangle(std::string &s, const SType &p) {
    switch (p.k) {
      case SKind::Unit: s += "u"; break;
      case SKind::Bool: s += "b"; break;
      case SKind::FInt: s += "i" + std::to_string(p.width); break;
      case SKind::FBits: s += "B" + std::to_string(p.width); break;
      case SKind::Str: s += "s"; break;
      case SKind::Vector:
        s += "V" + std::to_string(p.width) + "x";
        if (p.n_elems > 0 && p.elems) append_mangle(s, p.elems[0]);
        else s += "u";
        break;
      case SKind::Tuple:
        s += "T";
        if (p.struct_name_id) {
          s += "n" + std::to_string(p.struct_name_id);
        }
        s += std::to_string(p.n_elems);
        // Recursively encode element types so two structurally distinct
        // anonymous tuples with the same arity don't collide.
        if (p.n_elems > 0 && p.n_elems <= 4) {
          // For small tuples include each element; for larger structs
          // the struct_name_id already disambiguates.
          s += "$";
          for (uint32_t i = 0; i < p.n_elems; i++) {
            append_mangle(s, p.elems[i]);
            s += "_";
          }
          if (s.back() == '_') s.pop_back();
        }
        break;
      case SKind::Union:
        s += "U" + std::to_string(p.struct_name_id);
        break;
      case SKind::List:
        s += "L";
        break;
    }
  }

  std::string mangle_spec(std::string_view base,
                          const std::vector<SType> &params) {
    std::string s(base);
    if (params.empty()) return s;
    s += "$";
    for (const SType &p : params) {
      append_mangle(s, p);
      s += "_";
    }
    if (!s.empty() && s.back() == '_') s.pop_back();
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
                           std::unordered_set<uint32_t> &calls) {
    if (!e) return;
    switch (e->kind) {
      case ExprKind::Throw:
        direct = true;
        walk_throws_collect(e->value, direct, calls);
        return;
      case ExprKind::Try: {
        // A wildcard first arm consumes any throw escaping the body.
        bool consumes = (e->n_arms > 0 && e->arms[0].pat &&
                         e->arms[0].pat->kind == PatKind::Wildcard);
        if (!consumes) walk_throws_collect(e->body, direct, calls);
        // Catch arms themselves can re-throw or call may-throw fns;
        // those escapes do leave the surrounding Try.
        for (uint32_t i = 0; i < e->n_arms; i++) {
          walk_throws_collect(e->arms[i].guard, direct, calls);
          walk_throws_collect(e->arms[i].body, direct, calls);
        }
        return;
      }
      case ExprKind::Call:
        if (e->name.valid()) calls.insert(e->name.id);
        // Fall through to walk arguments below.
        break;
      default:
        break;
    }
    for (uint32_t i = 0; i < e->n_children; i++)
      walk_throws_collect(e->children[i], direct, calls);
    walk_throws_collect(e->cond, direct, calls);
    walk_throws_collect(e->then_e, direct, calls);
    walk_throws_collect(e->else_e, direct, calls);
    walk_throws_collect(e->value, direct, calls);
    walk_throws_collect(e->body, direct, calls);
    for (uint32_t i = 0; i < e->n_arms; i++) {
      walk_throws_collect(e->arms[i].guard, direct, calls);
      walk_throws_collect(e->arms[i].body, direct, calls);
    }
    for (uint32_t i = 0; i < e->n_fields; i++)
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
      std::unordered_set<uint32_t> calls;
    };
    std::unordered_map<uint32_t, Info> info;
    info.reserve(prog_.functions.size());
    for (FunDef *fd : prog_.functions) {
      Info &i = info[fd->name.id];
      walk_throws_collect(fd->body, i.direct, i.calls);
      if (i.direct) may_throw_funcs_.insert(fd->name.id);
    }
    bool changed = true;
    while (changed) {
      changed = false;
      for (const auto &kv : info) {
        if (may_throw_funcs_.count(kv.first)) continue;
        for (uint32_t callee : kv.second.calls) {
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
      for (uint32_t i = 0; i < fnt->n_children; i++) {
        SType pty = lower_type_into(out_, fnt->children[i]);
        if (pty.k == SKind::Unit) continue;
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
        params[0].struct_name_id == 0 &&
        params[0].n_elems == fd->n_params) {
      SType outer = params[0];
      params.clear();
      for (uint32_t i = 0; i < outer.n_elems; i++) {
        SType e = outer.elems[i];
        // Promote Unit elements to i64 placeholders so the LLVM
        // function signature has no `void` parameters.
        if (e.k == SKind::Unit) e = st(SKind::FInt, 64);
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
      if (value_ty.k == SKind::Unit) value_ty = st(SKind::FInt, 64);
      ret = out_->make_tuple_ty({value_ty,
                                 st(SKind::FInt, 64),   // payload
                                 st(SKind::FInt, 64)}); // status
    }
    // The cache key has to include the mangled name, so callers
    // that pre-suffix the mangled name (e.g. with `$RN` for
    // literal-arg-derived return widths) get distinct cache slots
    // and each gets its body actually built. Without this the
    // first caller's spec wins and later callers reference an
    // undefined symbol at link time.
    std::string key = spec_key(fd->name.id, params) + "|" + mangled;
    auto it = spec_cache_.find(key);
    if (it != spec_cache_.end()) return it->second;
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
    if (!body || depth > 6) return st(SKind::Unit);
    switch (body->kind) {
      case ExprKind::IntLit: return st(SKind::FInt, 64);
      case ExprKind::BoolLit: return st(SKind::Bool);
      case ExprKind::StringLit: return st(SKind::Str);
      case ExprKind::UnitLit: return st(SKind::Unit);
      case ExprKind::BitsLit: return st(SKind::FBits, 0);
      case ExprKind::Var: {
        // Look up the parameter index by name.
        for (uint32_t i = 0; i < fd->n_params && i < params.size(); i++) {
          if (fd->params[i]->name == body->name) return params[i];
        }
        // Register read.
        auto rit = prog_.registers.find(body->name.id);
        if (rit != prog_.registers.end())
          return lower_type_into(out_, rit->second);
        return st(SKind::Unit);
      }
      case ExprKind::Block: {
        if (body->n_children == 0) return st(SKind::Unit);
        return infer_body_return_type(body->children[body->n_children - 1],
                                      params, fd, depth + 1);
      }
      case ExprKind::If: {
        SType t = infer_body_return_type(body->then_e, params, fd, depth + 1);
        if (t.k != SKind::Unit) return t;
        return infer_body_return_type(body->else_e, params, fd, depth + 1);
      }
      case ExprKind::Let:
        return infer_body_return_type(body->body, params, fd, depth + 1);
      case ExprKind::Match: {
        // Walk the match arms and return the first non-Unit body type.
        // Used by read_gpr / write_gpr / etc whose body is a single
        // `match os { 8 => ..., 16 => ..., ... }` dispatch and whose
        // declared return type is the polymorphic `bits('os)`.
        for (uint32_t i = 0; i < body->n_arms; i++) {
          SType t = infer_body_return_type(body->arms[i].body, params, fd,
                                           depth + 1);
          if (t.k != SKind::Unit) return t;
        }
        return st(SKind::Unit);
      }
      case ExprKind::Index: {
        // For `vec[i]` where vec is a vector parameter, return the
        // element type. For `bv[hi..lo]` slice on a bitvector
        // parameter, return FBits with the literal slice width when
        // both endpoints are int literals.
        SType base = infer_body_return_type(body->value, params, fd,
                                            depth + 1);
        if (body->idx_lo && body->idx_lo->kind == ExprKind::IntLit &&
            body->idx_hi && body->idx_hi->kind == ExprKind::IntLit &&
            base.k == SKind::FBits) {
          int64_t hi = body->idx_lo->int_val;
          int64_t lo = body->idx_hi->int_val;
          if (hi >= lo)
            return st(SKind::FBits, uint32_t(hi - lo + 1));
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
          SType ta = infer_body_return_type(body->children[0], params, fd,
                                            depth + 1);
          if (ta.k != SKind::Unit) return ta;
        }
        if (is_known_cmp_op(n)) return st(SKind::Bool);
        // Look up declared return type.
        auto git = prog_.globals.find(body->name.id);
        if (git != prog_.globals.end() && git->second &&
            git->second->kind == TypeKind::Fn) {
          return lower_type_into(out_, git->second->result);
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
    if (!e) return st(SKind::Unit);
    switch (e->kind) {
      case ExprKind::IntLit: return st(SKind::FInt, 64);
      case ExprKind::BoolLit: return st(SKind::Bool);
      case ExprKind::StringLit: return st(SKind::Str);
      case ExprKind::UnitLit: return st(SKind::Unit);
      case ExprKind::BitsLit: return st(SKind::FBits, 0);
      case ExprKind::Var: {
        // Could be a local, register, or global. Best-effort lookup.
        auto lit = locals_.find(e->name.id);
        if (lit != locals_.end()) return value_ty_for(lit->second);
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
        if (t.k != SKind::Unit) return t;
        return infer_expr_type(e->else_e);
      }
      case ExprKind::Match: {
        for (uint32_t i = 0; i < e->n_arms; i++) {
          SType t = infer_expr_type(e->arms[i].body);
          if (t.k != SKind::Unit) return t;
        }
        return st(SKind::Unit);
      }
      case ExprKind::Call: {
        std::string n(interner_.str(e->name));
        if (is_known_arith_op(n) && e->n_children >= 1) {
          return infer_expr_type(e->children[0]);
        }
        if (is_known_cmp_op(n)) return st(SKind::Bool);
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
            if (fi != sit->second.field_index.end() &&
                fi->second < rt.n_elems) {
              return rt.elems[fi->second];
            }
          }
        }
        // Bitfield field: produce a slice-width FBits.
        auto bf = prog_.bitfield_field.find(e->name.id);
        if (bf != prog_.bitfield_field.end()) {
          int32_t hi, lo;
          uint32_t total_w;
          std::tie(hi, lo, total_w) = bf->second;
          return st(SKind::FBits, uint32_t(hi - lo + 1));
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
        for (uint32_t i = 0; i < e->n_children; i++) {
          elems.push_back(infer_expr_type(e->children[i]));
        }
        if (elems.empty()) return st(SKind::Unit);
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
          for (uint32_t i = 0; i < fnt->n_children; i++) {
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
    // If this function is an alternative of any overload set, record
    // the set's name id so the binop dispatch keeps the built-in
    // lowering for the operator (otherwise the body would recurse
    // back through the overload).
    cur_in_overload_id_ = 0;
    for (const auto &kv : prog_.overloads) {
      for (uint32_t alt : kv.second) {
        if (alt == fd->name.id) {
          cur_in_overload_id_ = kv.first;
          break;
        }
      }
      if (cur_in_overload_id_) break;
    }
    // Look up the val spec's TypeNode for this function. If present,
    // use its children for per-param type annotations — they preserve
    // `implicit('n)` info that the FunDef's source params lose when
    // the function body omits explicit types like
    // `function phys_read(n, addr) = ...`.
    const TypeNode *sig = nullptr;
    {
      auto sit = prog_.fn_signature_node.find(fd->name.id);
      if (sit != prog_.fn_signature_node.end()) sig = sit->second;
    }
    auto sig_param = [&](uint32_t i) -> const TypeNode * {
      if (sig && sig->kind == TypeNodeKind::Fn) {
        // The parser stores `(A, B) -> C` as Fn{children=[Tuple{A,B}],
        // result=C}, i.e. always exactly one child holding a Tuple.
        // Unwrap that Tuple before indexing.
        if (sig->n_children == 1 && sig->children[0] &&
            sig->children[0]->kind == TypeNodeKind::Tuple &&
            i < sig->children[0]->n_children) {
          return sig->children[0]->children[i];
        }
        if (i < sig->n_children) return sig->children[i];
      }
      return nullptr;
    };
    // Bind type variables that appear in parameter type annotations.
    // For each fd source param, walk its type annotation and bind any
    // referenced 'n / 'm / etc. to the corresponding width from the
    // SIR-level param type.
    for (uint32_t i = 0; i < fd->n_params; i++) {
      const TypeNode *tn = sig_param(i);
      if (!tn) tn = fd->params[i]->ty;
      if (tn) {
        SType pty;
        // Find the matching spec parameter, accounting for the
        // tuple-unwrap and implicit-pad cases below.
        if (params.size() == 1 && params[0].k == SKind::Tuple &&
            params[0].struct_name_id == 0 &&
            fd->n_params == params[0].n_elems &&
            i < params[0].n_elems) {
          pty = params[0].elems[i];
        } else if (fd->n_params > params.size()) {
          uint32_t implicit_n = uint32_t(fd->n_params - params.size());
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
      const TypeNode *rt = (sig && sig->kind == TypeNodeKind::Fn) ? sig->result
                                                                  : fd->return_ty;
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
    for (uint32_t i = 0; i < params.size(); i++)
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
        params[0].struct_name_id == 0 &&
        fd->n_params == params[0].n_elems) {
      const SType &outer = params[0];
      for (uint32_t i = 0; i < fd->n_params; i++) {
        SInstr ext;
        ext.k = IKind::TupleField;
        ext.args = {param_vals[0]};
        ext.int_val = int64_t(i);
        ext.ty = (i < outer.n_elems) ? outer.elems[i] : st(SKind::FInt, 64);
        ValueId v = emit(std::move(ext));
        if (fd->params[i]->name.valid())
          locals_[fd->params[i]->name.id] = v;
      }
    } else {
      // Bind source-level parameters. When fd has more params than the
      // spec — e.g. Sail's `implicit('n)` first parameter — bind the
      // leading implicit ones to constant 0 first.
      uint32_t implicit_n =
          (fd->n_params > params.size())
              ? uint32_t(fd->n_params - params.size())
              : 0;
      for (uint32_t i = 0; i < implicit_n; i++) {
        // Implicit numeric parameters (`implicit('n)`) carry the
        // concrete value of the type variable at runtime. Look up
        // the typevar binding (populated by the param/return type
        // walks above) and emit that constant. Falling back to 0
        // here was a real bug — sail-x86's `phys_read(n, addr)`
        // ended up calling `__read_mem(addr, 0)`, so the host
        // returned 0 bytes and the decoder fetched garbage.
        int64_t v_int = 0;
        const TypeNode *pt = sig_param(i);
        if (!pt) pt = fd->params[i]->ty;
        if (pt && pt->kind == TypeNodeKind::Implicit && pt->width_nexp &&
            pt->width_nexp->kind == NExpKind::Var &&
            pt->width_nexp->name.valid()) {
          auto it = typevar_bindings_.find(pt->width_nexp->name.id);
          if (it != typevar_bindings_.end()) v_int = it->second;
        }
        ValueId v = emit_const_int(v_int);
        if (fd->params[i]->name.valid())
          locals_[fd->params[i]->name.id] = v;
      }
      for (uint32_t i = 0; i < params.size(); i++) {
        uint32_t fd_idx = implicit_n + i;
        if (fd_idx < fd->n_params && fd->params[fd_idx]->name.valid())
          locals_[fd->params[fd_idx]->name.id] = param_vals[i];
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
        } else if (cur_->return_ty.k == SKind::FInt && actual.k == SKind::FBits) {
          // Body produced a bitvector but the upstream inference guessed
          // a plain int. Prefer the body's view.
          cur_->return_ty = actual;
        } else if (cur_->return_ty.k == SKind::Tuple && actual.k == SKind::Tuple &&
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
          for (uint32_t i = 0; i < cur_->return_ty.n_elems; i++) {
            const SType &de = cur_->return_ty.elems[i];
            if (de.k == SKind::Unit || (de.k == SKind::FInt && de.width == 0) ||
                (de.k == SKind::FBits && de.width == 0)) {
              has_default = true;
              break;
            }
          }
          if (has_default) {
            for (uint32_t i = 0; i < actual.n_elems; i++) {
              if (actual.elems[i].k != cur_->return_ty.elems[i].k ||
                  actual.elems[i].width != cur_->return_ty.elems[i].width) {
                cur_->return_ty = actual;
                break;
              }
            }
          }
        }
      }
      SInstr retI;
      retI.k = IKind::Ret;
      retI.ty = cur_->return_ty;
      if (cur_->return_ty.k != SKind::Unit && result != kInvalidValue) {
        retI.args.push_back(result);
      }
      cur_->instrs.push_back(std::move(retI));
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
          SInstr ext;
          ext.k = IKind::TupleField;
          ext.args = {result};
          ext.int_val = 0;
          ext.ty = body_ty.elems[0];
          result = emit(std::move(ext));
        }
        v = coerce(result, user_ret_ty);
      }
      ValueId zero_payload = emit_const_int(0, 64);
      ValueId ok_status = emit_const_int(0, 64);
      SInstr mk;
      mk.k = IKind::MakeTuple;
      mk.ty = cur_->return_ty;
      mk.args = {v, zero_payload, ok_status};
      ValueId ok = emit(std::move(mk));
      emit_void(IKind::Ret, cur_->return_ty, {ok});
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
  uint32_t cur_in_overload_id_ = 0;
  // Cache: operator name id -> whether at least one of its overload
  // alternatives is a user-defined function (not a val-only stub).
  // Avoids re-walking prog_.overloads on every binop.
  std::unordered_map<uint32_t, bool> overload_has_user_alt_;

  // Type variable bindings for the current specialization. When a
  // function's parameter is `bits('n)` and the spec is built with
  // FBits(8), 'n is bound to 8 here. References to 'n in expression
  // position lower to that constant.
  std::unordered_map<uint32_t, int64_t> typevar_bindings_;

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
  bool eval_nexp(const NExp *n, int64_t *out) {
    if (!n) return false;
    switch (n->kind) {
      case NExpKind::Const: *out = n->int_val; return true;
      case NExpKind::Var: {
        if (!n->name.valid()) return false;
        auto it = typevar_bindings_.find(n->name.id);
        if (it == typevar_bindings_.end()) return false;
        *out = it->second;
        return true;
      }
      case NExpKind::Add: {
        int64_t a, b;
        if (!eval_nexp(n->l, &a) || !eval_nexp(n->r, &b)) return false;
        *out = a + b;
        return true;
      }
      case NExpKind::Sub: {
        int64_t a, b;
        if (!eval_nexp(n->l, &a) || !eval_nexp(n->r, &b)) return false;
        *out = a - b;
        return true;
      }
      case NExpKind::Mul: {
        int64_t a, b;
        if (!eval_nexp(n->l, &a) || !eval_nexp(n->r, &b)) return false;
        *out = a * b;
        return true;
      }
      case NExpKind::Neg: {
        int64_t a;
        if (!eval_nexp(n->l, &a)) return false;
        *out = -a;
        return true;
      }
      case NExpKind::Pow2: {
        int64_t a;
        if (!eval_nexp(n->l, &a)) return false;
        if (a < 0 || a >= 63) return false;
        *out = int64_t(1) << a;
        return true;
      }
      case NExpKind::Times2: {
        int64_t a;
        if (!eval_nexp(n->l, &a)) return false;
        *out = a * 2;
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
    if (!tn) return;
    if (tn->kind == TypeNodeKind::Bits || tn->kind == TypeNodeKind::IntLit) {
      if (tn->width_nexp && tn->width_nexp->kind == NExpKind::Var &&
          tn->width_nexp->name.valid()) {
        if (sty.k == SKind::FBits || sty.k == SKind::FInt) {
          typevar_bindings_[tn->width_nexp->name.id] = int64_t(sty.width);
        }
      }
    }
    if (tn->kind == TypeNodeKind::Tuple && sty.k == SKind::Tuple) {
      for (uint32_t i = 0;
           i < tn->n_children && i < sty.n_elems; i++) {
        bind_typevars(tn->children[i], sty.elems[i]);
      }
    }
    if (tn->kind == TypeNodeKind::Vector && sty.k == SKind::Vector) {
      // The vector's length nexp could itself be a typevar.
      if (tn->width_nexp && tn->width_nexp->kind == NExpKind::Var &&
          tn->width_nexp->name.valid()) {
        typevar_bindings_[tn->width_nexp->name.id] = int64_t(sty.width);
      }
    }
  }

  // Mutable bindings (introduced by `var`): name -> (alloca slot, type).
  // Var reads load from the slot; Assign writes store to it.
  struct MutableSlot {
    ValueId slot;
    SType ty;
  };
  std::unordered_map<uint32_t, MutableSlot> mutables_;

  // Look up the SIR type of a previously-emitted ValueId. We walk the
  // current function's instruction list backward — fine because most
  // operands are recently produced. Phase 4 will track this in a map.
  SType value_ty_for(ValueId v) {
    if (v == kInvalidValue) return st(SKind::Unit);
    // Parameters are 0..n_params-1 and have known types.
    if (v < uint32_t(cur_->param_tys.size())) return cur_->param_tys[v];
    for (auto it = cur_->instrs.rbegin(); it != cur_->instrs.rend(); ++it) {
      if (it->result == v) return it->ty;
    }
    for (const auto &a : cur_->entry_allocas)
      if (a.result == v) return st(SKind::FInt, 64);  // pointer slot — type elided
    return st(SKind::Unit);
  }

  ValueId emit(SInstr instr) {
    if (instr.k != IKind::Ret && instr.k != IKind::Store &&
        instr.k != IKind::Br && instr.k != IKind::CondBr &&
        instr.k != IKind::Label) {
      instr.result = cur_->fresh();
    }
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

  // Same as emit_op, but for opcodes that don't yield a result value
  // (Ret / Store / terminators). The instruction is appended directly;
  // no fresh ValueId is allocated.
  void emit_void(IKind k, SType ty, std::vector<ValueId> args) {
    SInstr i;
    i.k = k;
    i.ty = ty;
    i.args = std::move(args);
    cur_->instrs.push_back(std::move(i));
  }

  ValueId emit_const_int(int64_t v, uint32_t width = 64) {
    SInstr i;
    i.k = IKind::ConstInt;
    i.ty = st(SKind::FInt, width);
    i.int_val = v;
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
        for (uint32_t i = 0; i < ty.n_elems; i++) {
          SType et = ty.elems[i];
          if (et.k == SKind::Unit) et = st(SKind::FInt, 64);
          args.push_back(emit_zero_of(et));
        }
        return emit_op(IKind::MakeTuple, ty, std::move(args));
      }
      case SKind::Str: {
        SInstr s;
        s.k = IKind::ConstStr;
        s.ty = st(SKind::Str);
        s.str_val = interner_.intern("");
        return emit(std::move(s));
      }
      case SKind::Unit:
      default:
        return emit_const_int(0, 64);
    }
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
    SInstr mk;
    mk.k = IKind::MakeTuple;
    mk.ty = cur_->return_ty;
    mk.args = {zero_v, payload, one};
    ValueId err = emit(std::move(mk));
    emit_void(IKind::Ret, cur_->return_ty, {err});
  }

  // Coerce a value to the given target SIR type by inserting zext /
  // sext / trunc instructions as needed. Used by operator lowering to
  // make mixed-width operands match.
  ValueId coerce(ValueId v, SType target) {
    auto width_of = [](SType s) -> uint32_t {
      switch (s.k) {
        case SKind::Bool: return 1;
        case SKind::FBits:
        case SKind::FInt: return s.width ? s.width : 64;
        default: return 0;
      }
    };
    uint32_t tw = width_of(target);
    // If the source value is missing or its SIR type doesn't fit a
    // numeric LLVM type (Unit, Tuple, Str, ...), produce a fresh zero
    // of the target type. This keeps coerce safe to call from any
    // operand site and avoids IR with `void` operands or `undef`
    // references when sema couldn't infer a useful type for the
    // upstream expression.
    if (v == kInvalidValue) {
      uint32_t w = tw ? tw : 64;
      return emit_const_int(0, w);
    }
    SType src = value_ty_for(v);
    // Non-numeric source/target (Str, Tuple, Vector) — pass through if
    // the kinds match. Otherwise we can't represent the conversion at
    // SIR level, so fall back to a zero placeholder.
    if (src.k == target.k && (src.k == SKind::Str || src.k == SKind::Tuple ||
                              src.k == SKind::Vector || src.k == SKind::Unit ||
                              src.k == SKind::Union || src.k == SKind::List)) {
      return v;
    }
    uint32_t sw = width_of(src);
    if (sw == 0) {
      uint32_t w = tw ? tw : 64;
      return emit_const_int(0, w);
    }
    if (tw == 0 || sw == tw) return v;
    SInstr i;
    if (tw > sw) {
      i.k = IKind::ZExt;
    } else {
      i.k = IKind::Trunc;
    }
    i.ty = target;
    i.args = {v};
    return emit(std::move(i));
  }

  // Emit an entry-block alloca for a value of type `ty`. Returns the
  // ValueId that holds the resulting pointer. The instruction lives in
  // entry_allocas so the LLVM emitter can hoist it to the function entry.
  ValueId emit_alloca(SType ty) {
    SInstr i;
    i.k = IKind::Alloca;
    i.ty = ty;  // ty is the *pointed-to* type; LLVM emitter prints accordingly
    i.result = cur_->fresh();
    cur_->entry_allocas.push_back(i);
    return i.result;
  }

  // Update the value at `lhs` to `new_val`. lhs may be a Var (write
  // through register / mutable / immutable rebind) or a nested Field
  // chain rooted at a Var. Used by Field-LHS assignment lowering to
  // handle `state.inner.x = ...` recursively.
  ValueId update_field_chain(Expr *lhs, ValueId new_val) {
    if (!lhs) return kInvalidValue;
    if (lhs->kind == ExprKind::Var) {
      uint32_t base_id = lhs->name.id;
      if (prog_.registers.find(base_id) != prog_.registers.end()) {
        SType rty = lower_type_into(out_, prog_.registers.at(base_id));
        ValueId v = coerce(new_val, rty);
        SInstr st_;
        st_.k = IKind::RegStore;
        st_.ty = rty;
        st_.args = {v};
        st_.str_val = Symbol{base_id};
        cur_->instrs.push_back(std::move(st_));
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
      if (si_it == prog_.structs.end()) return kInvalidValue;
      const StructInfo &si = si_it->second;
      auto fi = si.field_index.find(lhs->name.id);
      if (fi == si.field_index.end()) return kInvalidValue;
      uint32_t fidx = fi->second;
      std::vector<ValueId> vals(si.field_names.size(), kInvalidValue);
      std::vector<SType> elem_tys;
      for (uint32_t i = 0; i < si.field_names.size(); i++) {
        SInstr ext;
        ext.k = IKind::TupleField;
        ext.args = {parent_val};
        ext.int_val = int64_t(i);
        ext.ty = (i < parent_ty.n_elems) ? parent_ty.elems[i]
                                         : st(SKind::FInt, 64);
        vals[i] = emit(std::move(ext));
        elem_tys.push_back(ext.ty);
      }
      vals[fidx] = coerce(new_val, elem_tys[fidx]);
      SType tt = out_->make_tuple_ty(elem_tys);
      tt.struct_name_id = parent_ty.struct_name_id;
      SInstr mk;
      mk.k = IKind::MakeTuple;
      mk.ty = tt;
      mk.args = vals;
      ValueId new_parent = emit(std::move(mk));
      return update_field_chain(parent, new_parent);
    }
    if (lhs->kind == ExprKind::Index && lhs->value && lhs->idx_lo &&
        !lhs->idx_hi) {
      // vec[i] = new_val: read the parent vector, build a VecUpdate
      // with the new element, and recurse on the parent.
      Expr *parent = lhs->value;
      ValueId parent_val = lower_expr(parent);
      SType parent_ty = value_ty_for(parent_val);
      if (parent_ty.k != SKind::Vector) return kInvalidValue;
      ValueId idx = lower_expr(lhs->idx_lo);
      idx = coerce(idx, st(SKind::FInt, 64));
      SType elem_ty = (parent_ty.elems && parent_ty.n_elems > 0)
                          ? parent_ty.elems[0]
                          : st(SKind::FInt, 64);
      ValueId new_elem = coerce(new_val, elem_ty);
      SInstr upd;
      upd.k = IKind::VecUpdate;
      upd.ty = parent_ty;
      upd.args = {parent_val, idx, new_elem};
      ValueId updated = emit(std::move(upd));
      return update_field_chain(parent, updated);
    }
    return kInvalidValue;
  }

  void emit_store(ValueId ptr, ValueId val, SType ty) {
    emit_void(IKind::Store, ty, {ptr, val});
  }

  ValueId emit_load(ValueId ptr, SType ty) {
    return emit_op(IKind::Load, ty, {ptr});
  }

  void emit_br(uint32_t target) {
    SInstr i;
    i.k = IKind::Br;
    i.int_val = int64_t(target);
    cur_->instrs.push_back(std::move(i));
  }

  void emit_cond_br(ValueId cond, uint32_t bb_then, uint32_t bb_else) {
    // Always coerce the condition to i1 — the lower_expr that produced
    // it may have given us an i64 (Bool inferred as Int permissively).
    cond = coerce(cond, st(SKind::Bool));
    SInstr i;
    i.k = IKind::CondBr;
    i.args = {cond};
    i.int_val = int64_t(bb_then);
    i.int_val2 = int64_t(bb_else);
    cur_->instrs.push_back(std::move(i));
  }

  void emit_label(uint32_t bb) {
    SInstr i;
    i.k = IKind::Label;
    i.int_val = int64_t(bb);
    cur_->instrs.push_back(std::move(i));
  }

  // Number of bits in a BitsLit literal's source text (`0x12` -> 8,
  // `0b1010` -> 4). Returns 0 for anything unrecognised.
  uint32_t bits_lit_width(Symbol text_sym) const {
    std::string text(interner_.str(text_sym));
    if (text.size() < 2 || text[0] != '0') return 0;
    uint32_t w = 0;
    if (text[1] == 'x' || text[1] == 'X') {
      for (size_t i = 2; i < text.size(); i++) {
        char c = text[i];
        if (c == '_') continue;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
            (c >= 'A' && c <= 'F'))
          w += 4;
      }
      return w;
    }
    if (text[1] == 'b' || text[1] == 'B') {
      for (size_t i = 2; i < text.size(); i++) {
        char c = text[i];
        if (c == '_') continue;
        if (c == '0' || c == '1') w += 1;
      }
      return w;
    }
    return 0;
  }

  // Width of a sub-pattern inside a BitsConcat. Returns 0 if the
  // width can't be determined statically — in which case the concat
  // can't be laid out and the whole match falls back to "no match".
  uint32_t concat_child_width(Pattern *p) const {
    if (!p) return 0;
    switch (p->kind) {
      case PatKind::BitsLit: return bits_lit_width(p->name);
      case PatKind::Typed: {
        if (p->ty && (p->ty->kind == TypeNodeKind::Bits ||
                      p->ty->kind == TypeNodeKind::Bit)) {
          if (p->ty->bits_width > 0) return uint32_t(p->ty->bits_width);
          if (p->ty->kind == TypeNodeKind::Bit) return 1;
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
  ValueId emit_bits_slice(ValueId scrut, SType scrut_ty, uint32_t lo,
                          uint32_t width) {
    uint32_t total = scrut_ty.width ? scrut_ty.width : 64;
    // Shift right by `lo`, then truncate to `width`.
    ValueId shifted = scrut;
    if (lo > 0) {
      ValueId shamt = emit_const_int(int64_t(lo), total);
      shifted = emit_op(IKind::LShr, scrut_ty, {scrut, shamt});
    }
    if (width == total) return shifted;
    return emit_op(IKind::Trunc, st(SKind::FBits, width), {shifted});
  }

  // Returns an i1 ValueId that's true iff the scrutinee matches the
  // given pattern. Wildcards / vars always match. Sub-patterns of a
  // tuple are tested element-by-element and ANDed.
  ValueId test_pattern(Pattern *p, ValueId scrut, SType scrut_ty) {
    if (!p) return emit_const_int(1, 1);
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
          uint32_t w = scrut_ty.width ? scrut_ty.width : 64;
          ValueId k = emit_const_int(eit->second, w);
          return emit_op(IKind::ICmpEq, st(SKind::Bool), {scrut, k});
        }
        auto uvr = prog_.union_variant_ref.find(p->name.id);
        if (uvr != prog_.union_variant_ref.end() &&
            uvr->second.arity == 0 && scrut_ty.k == SKind::Union) {
          // Nullary union variant: just compare the tag.
          SInstr ext;
          ext.k = IKind::UnionTag;
          ext.args = {scrut};
          ext.ty = st(SKind::FInt, 64);
          ValueId tag = emit(std::move(ext));
          ValueId k = emit_const_int(uvr->second.tag);
          return emit_op(IKind::ICmpEq, st(SKind::Bool), {tag, k});
        }
        return emit_const_int(1, 1);
      }
      case PatKind::IntLit: {
        // Can only compare against numeric scrutinees.
        if (scrut_ty.k != SKind::FInt && scrut_ty.k != SKind::FBits &&
            scrut_ty.k != SKind::Bool) {
          return emit_const_int(0, 1);
        }
        uint32_t w = scrut_ty.width ? scrut_ty.width
                                    : (scrut_ty.k == SKind::Bool ? 1 : 64);
        ValueId k = emit_const_int(p->int_val, w);
        ValueId s = coerce(scrut, scrut_ty);
        return emit_op(IKind::ICmpEq, st(SKind::Bool), {s, k});
      }
      case PatKind::BitsLit: {
        if (scrut_ty.k != SKind::FInt && scrut_ty.k != SKind::FBits &&
            scrut_ty.k != SKind::Bool) {
          return emit_const_int(0, 1);
        }
        Expr tmp{};
        tmp.kind = ExprKind::BitsLit;
        tmp.name = p->name;
        ValueId k = lower_expr(&tmp);
        return emit_op(IKind::ICmpEq, st(SKind::Bool), {scrut, k});
      }
      case PatKind::StringLit: {
        // Compare via runtime sail_string_eq.
        if (scrut_ty.k != SKind::Str) return emit_const_int(0, 1);
        Expr tmp{};
        tmp.kind = ExprKind::StringLit;
        tmp.name = p->name;
        ValueId k = lower_expr(&tmp);
        SInstr c;
        c.k = IKind::Call;
        c.callee = interner_.intern("sail_string_eq");
        c.ty = st(SKind::FInt, 32);
        c.args = {scrut, k};
        ValueId raw = emit(std::move(c));
        ValueId zero = emit_const_int(0, 32);
        return emit_op(IKind::ICmpNe, st(SKind::Bool), {raw, zero});
      }
      case PatKind::BoolLit: {
        if (scrut_ty.k != SKind::FInt && scrut_ty.k != SKind::FBits &&
            scrut_ty.k != SKind::Bool) {
          return emit_const_int(0, 1);
        }
        ValueId k = emit_const_int(p->bool_val ? 1 : 0, 1);
        return emit_op(IKind::ICmpEq, st(SKind::Bool), {scrut, k});
      }
      case PatKind::Constructor: {
        // list(int) constructor patterns: Nil() / Cons(h, t) over an
        // SKind::List scrutinee. Routes through the runtime helpers.
        if (scrut_ty.k == SKind::List) {
          std::string nm(interner_.str(p->name));
          if ((nm == "Nil" || nm == "nil") && p->n_children == 0) {
            SInstr ie;
            ie.k = IKind::Call;
            ie.ty = st(SKind::Bool);
            ie.callee = interner_.intern("sail_list_is_empty");
            ie.args = {scrut};
            return emit(std::move(ie));
          }
          if (nm == "Cons" && p->n_children == 2) {
            SInstr ie;
            ie.k = IKind::Call;
            ie.ty = st(SKind::Bool);
            ie.callee = interner_.intern("sail_list_is_empty");
            ie.args = {scrut};
            ValueId empty = emit(std::move(ie));
            ValueId notempty =
                emit_op(IKind::Not, st(SKind::Bool), {empty});
            SInstr hi;
            hi.k = IKind::Call;
            hi.ty = st(SKind::FInt, 64);
            hi.callee = interner_.intern("sail_list_head");
            hi.args = {scrut};
            ValueId h = emit(std::move(hi));
            SInstr ti;
            ti.k = IKind::Call;
            ti.ty = st(SKind::List);
            ti.callee = interner_.intern("sail_list_tail");
            ti.args = {scrut};
            ValueId t_ = emit(std::move(ti));
            ValueId hc =
                test_pattern(p->children[0], h, st(SKind::FInt, 64));
            ValueId tc =
                test_pattern(p->children[1], t_, st(SKind::List));
            ValueId acc =
                emit_op(IKind::And, st(SKind::Bool), {notempty, hc});
            return emit_op(IKind::And, st(SKind::Bool), {acc, tc});
          }
        }
        // Enum variant pattern: compare scrutinee against the variant tag.
        auto eit = prog_.enum_variant_value.find(p->name.id);
        if (eit != prog_.enum_variant_value.end() && p->n_children == 0) {
          uint32_t w = scrut_ty.width ? scrut_ty.width : 64;
          ValueId k = emit_const_int(eit->second, w);
          return emit_op(IKind::ICmpEq, st(SKind::Bool), {scrut, k});
        }
        // Union variant pattern: tag check AND each payload sub-pattern.
        auto uvr = prog_.union_variant_ref.find(p->name.id);
        if (uvr != prog_.union_variant_ref.end() &&
            scrut_ty.k == SKind::Union) {
          SInstr tagi;
          tagi.k = IKind::UnionTag;
          tagi.ty = st(SKind::FInt, 64);
          tagi.args = {scrut};
          ValueId tag = emit(std::move(tagi));
          ValueId k = emit_const_int(uvr->second.tag);
          SInstr cmp;
          cmp.k = IKind::ICmpEq;
          cmp.ty = st(SKind::Bool);
          cmp.args = {tag, k};
          ValueId acc = emit(std::move(cmp));
          // Look up the variant's payload field types so each sub-pattern
          // is tested against the value at its real declared type rather
          // than a flat i64 slot.
          const std::vector<SType> *payload = nullptr;
          auto uinfo_it = out_->union_info.find(uvr->second.union_id);
          if (uinfo_it != out_->union_info.end() &&
              size_t(uvr->second.tag) < uinfo_it->second.size()) {
            payload = &uinfo_it->second[size_t(uvr->second.tag)];
          }
          for (uint32_t i = 0; i < p->n_children; i++) {
            SType ety = (payload && i < payload->size())
                            ? (*payload)[i]
                            : st(SKind::FInt, 64);
            SInstr ext2;
            ext2.k = IKind::UnionGetField;
            ext2.args = {scrut};
            ext2.int_val = int64_t(uvr->second.tag);
            ext2.int_val2 = int64_t(i);
            ext2.ty = ety;
            ValueId child = emit(std::move(ext2));
            ValueId sub = test_pattern(p->children[i], child, ety);
            acc = emit_op(IKind::And, st(SKind::Bool), {acc, sub});
          }
          return acc;
        }
        return emit_const_int(0, 1);
      }
      case PatKind::Tuple: {
        // AND together the per-element matches.
        ValueId acc = emit_const_int(1, 1);
        for (uint32_t i = 0; i < p->n_children; i++) {
          if (i >= scrut_ty.n_elems) break;
          // Extract scrut[i].
          SType ety = scrut_ty.elems[i];
          SInstr ext;
          ext.k = IKind::TupleField;
          ext.args = {scrut};
          ext.int_val = int64_t(i);
          ext.ty = ety;
          ValueId child = emit(std::move(ext));
          ValueId child_cond = test_pattern(p->children[i], child, ety);
          acc = emit_op(IKind::And, st(SKind::Bool), {acc, child_cond});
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
        if (sit == prog_.structs.end()) return emit_const_int(1, 1);
        const StructInfo &si = sit->second;
        ValueId acc = emit_const_int(1, 1);
        for (uint32_t i = 0; i < p->n_fields; i++) {
          auto fi = si.field_index.find(p->fields[i].name.id);
          if (fi == si.field_index.end()) continue;
          uint32_t idx = fi->second;
          SType ety = (idx < scrut_ty.n_elems) ? scrut_ty.elems[idx]
                                               : st(SKind::FInt, 64);
          SInstr ext;
          ext.k = IKind::TupleField;
          ext.args = {scrut};
          ext.int_val = int64_t(idx);
          ext.ty = ety;
          ValueId child = emit(std::move(ext));
          ValueId child_cond =
              test_pattern(p->fields[i].pat, child, ety);
          acc = emit_op(IKind::And, st(SKind::Bool), {acc, child_cond});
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
      case PatKind::BitsConcat: {
        // p0 @ p1 @ ... @ pN on a bitvector scrutinee. Each child has
        // a known static width; walk left-to-right laying them out
        // with the first child occupying the HIGH bits (Sail dec
        // order). For each child, extract its slice from the
        // scrutinee and recursively test_pattern the child against
        // that slice, ANDing all results.
        if (scrut_ty.k != SKind::FBits) return emit_const_int(0, 1);
        uint32_t total = scrut_ty.width;
        std::vector<uint32_t> widths(p->n_children, 0);
        uint32_t sum = 0;
        for (uint32_t i = 0; i < p->n_children; i++) {
          widths[i] = concat_child_width(p->children[i]);
          sum += widths[i];
        }
        if (sum == 0 || sum > total) return emit_const_int(0, 1);
        ValueId acc = emit_const_int(1, 1);
        uint32_t consumed = 0;
        for (uint32_t i = 0; i < p->n_children; i++) {
          uint32_t w = widths[i];
          if (w == 0) return emit_const_int(0, 1);
          uint32_t lo = total - consumed - w;
          ValueId slice = emit_bits_slice(scrut, scrut_ty, lo, w);
          SType sty = st(SKind::FBits, w);
          ValueId sub = test_pattern(p->children[i], slice, sty);
          acc = emit_op(IKind::And, st(SKind::Bool), {acc, sub});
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
    if (!p) return;
    if (p->kind == PatKind::Var && p->name.valid()) {
      // Don't bind enum or nullary union variants — those are
      // constructor patterns mis-parsed as Vars, not bindings.
      bool is_enum_variant =
          prog_.enum_variant_value.find(p->name.id) !=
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
      for (uint32_t i = 0; i < p->n_children; i++) {
        if (i >= scrut_ty.n_elems) break;
        SType ety = scrut_ty.elems[i];
        SInstr ext;
        ext.k = IKind::TupleField;
        ext.args = {scrut};
        ext.int_val = int64_t(i);
        ext.ty = ety;
        ValueId child = emit(std::move(ext));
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
          SInstr hi;
          hi.k = IKind::Call;
          hi.ty = st(SKind::FInt, 64);
          hi.callee = interner_.intern("sail_list_head");
          hi.args = {scrut};
          ValueId h = emit(std::move(hi));
          SInstr ti;
          ti.k = IKind::Call;
          ti.ty = st(SKind::List);
          ti.callee = interner_.intern("sail_list_tail");
          ti.args = {scrut};
          ValueId t_ = emit(std::move(ti));
          bind_pattern_locals(p->children[0], h, st(SKind::FInt, 64));
          bind_pattern_locals(p->children[1], t_, st(SKind::List));
          return;
        }
        if (nm == "Nil" || nm == "nil") return;
      }
      // Union pattern: extract each payload field at the variant's
      // declared SIR type via UnionGetField.
      auto uvr = prog_.union_variant_ref.find(p->name.id);
      if (uvr != prog_.union_variant_ref.end() &&
          scrut_ty.k == SKind::Union) {
        const std::vector<SType> *payload = nullptr;
        auto uinfo_it = out_->union_info.find(uvr->second.union_id);
        if (uinfo_it != out_->union_info.end() &&
            size_t(uvr->second.tag) < uinfo_it->second.size()) {
          payload = &uinfo_it->second[size_t(uvr->second.tag)];
        }
        for (uint32_t i = 0; i < p->n_children; i++) {
          SType ety = (payload && i < payload->size())
                          ? (*payload)[i]
                          : st(SKind::FInt, 64);
          SInstr ext;
          ext.k = IKind::UnionGetField;
          ext.args = {scrut};
          ext.int_val = int64_t(uvr->second.tag);
          ext.int_val2 = int64_t(i);
          ext.ty = ety;
          ValueId child = emit(std::move(ext));
          bind_pattern_locals(p->children[i], child, ety);
        }
      } else {
        // Extraction isn't possible (scrut isn't a union value).
        // Bind each sub-pattern to a fresh zero so the body can lower.
        for (uint32_t i = 0; i < p->n_children; i++) {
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
          for (uint32_t i = 0; i < p->n_fields; i++) {
            auto fi = si.field_index.find(p->fields[i].name.id);
            if (fi == si.field_index.end()) continue;
            uint32_t idx = fi->second;
            SType ety = (idx < scrut_ty.n_elems) ? scrut_ty.elems[idx]
                                                 : st(SKind::FInt, 64);
            SInstr ext;
            ext.k = IKind::TupleField;
            ext.args = {scrut};
            ext.int_val = int64_t(idx);
            ext.ty = ety;
            ValueId child = emit(std::move(ext));
            bind_pattern_locals(p->fields[i].pat, child, ety);
          }
        }
      }
    }
    if (p->kind == PatKind::Typed && p->inner) {
      bind_pattern_locals(p->inner, scrut, scrut_ty);
    }
    if (p->kind == PatKind::As) {
      if (p->inner) bind_pattern_locals(p->inner, scrut, scrut_ty);
      if (p->name.valid()) locals_[p->name.id] = scrut;
    }
    if (p->kind == PatKind::Tuple && scrut_ty.k != SKind::Tuple) {
      // Same fallback for tuple patterns where the scrut isn't a tuple.
      for (uint32_t i = 0; i < p->n_children; i++) {
        ValueId zero = emit_const_int(0);
        bind_pattern_locals(p->children[i], zero, st(SKind::FInt, 64));
      }
    }
    if (p->kind == PatKind::BitsConcat) {
      // Bind each sub-pattern's Vars to the corresponding slice. The
      // layout mirrors test_pattern: first child is the high bits,
      // last child is the low bits.
      if (scrut_ty.k != SKind::FBits) return;
      uint32_t total = scrut_ty.width;
      std::vector<uint32_t> widths(p->n_children, 0);
      uint32_t sum = 0;
      for (uint32_t i = 0; i < p->n_children; i++) {
        widths[i] = concat_child_width(p->children[i]);
        sum += widths[i];
      }
      if (sum == 0 || sum > total) return;
      uint32_t consumed = 0;
      for (uint32_t i = 0; i < p->n_children; i++) {
        uint32_t w = widths[i];
        if (w == 0) return;
        uint32_t lo = total - consumed - w;
        ValueId slice = emit_bits_slice(scrut, scrut_ty, lo, w);
        bind_pattern_locals(p->children[i], slice, st(SKind::FBits, w));
        consumed += w;
      }
    }
  }

  ValueId lower_expr(Expr *e) {
    if (!e) return kInvalidValue;
    switch (e->kind) {
      case ExprKind::IntLit: {
        SInstr i;
        i.k = IKind::ConstInt;
        i.ty = st(SKind::FInt, 64);
        i.int_val = e->int_val;
        return emit(std::move(i));
      }
      case ExprKind::StringLit: {
        SInstr i;
        i.k = IKind::ConstStr;
        i.ty = st(SKind::Str);
        i.str_val = e->name;
        return emit(std::move(i));
      }
      case ExprKind::BoolLit: {
        SInstr i;
        i.k = IKind::ConstBool;
        i.ty = st(SKind::Bool);
        i.bool_val = e->bool_val;
        return emit(std::move(i));
      }
      case ExprKind::UnitLit: {
        SInstr i;
        i.k = IKind::ConstUnit;
        i.ty = st(SKind::Unit);
        return emit(std::move(i));
      }
      case ExprKind::BitsLit: {
        // The parser stored the literal text in e->name (e.g., "0xff", "0b1010").
        std::string text(interner_.str(e->name));
        uint32_t width = 0;
        uint64_t value = 0;
        if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
          for (size_t i = 2; i < text.size(); i++) {
            char c = text[i];
            if (c == '_') continue;
            int d = 0;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = 10 + c - 'a';
            else if (c >= 'A' && c <= 'F') d = 10 + c - 'A';
            else continue;
            value = (value << 4) | uint64_t(d);
            width += 4;
          }
        } else if (text.size() >= 2 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B')) {
          for (size_t i = 2; i < text.size(); i++) {
            char c = text[i];
            if (c == '_') continue;
            if (c != '0' && c != '1') continue;
            value = (value << 1) | uint64_t(c - '0');
            width += 1;
          }
        }
        if (width == 0) width = 1;
        // If the surrounding context expects a wider FBits, widen the
        // literal up to that width. The literal value is the same;
        // only the SIR width changes. Avoids the trap where
        // \`scaled(0x4, 4)\` builds a bits(4) spec because the natural
        // width of \`0x4\` is 4 bits and no expected type was honoured.
        uint32_t target_w = width;
        if (!expected_ty_stack_.empty()) {
          const SType &exp = expected_ty_stack_.back();
          if (exp.k == SKind::FBits && exp.width >= width) {
            target_w = exp.width;
          }
        }
        SInstr i;
        i.k = IKind::ConstInt;
        i.ty = st(SKind::FBits, target_w);
        i.int_val = int64_t(value);
        return emit(std::move(i));
      }
      case ExprKind::Var: {
        // Mutable read: load from the slot.
        auto mit = mutables_.find(e->name.id);
        if (mit != mutables_.end())
          return emit_load(mit->second.slot, mit->second.ty);
        auto it = locals_.find(e->name.id);
        if (it != locals_.end()) return it->second;
        // Register read: load from the global @<reg>.
        auto rit = prog_.registers.find(e->name.id);
        if (rit != prog_.registers.end()) {
          SType rty = lower_type_into(out_, rit->second);
          // Registers whose declared type is Unit (unknown / vector /
          // unsupported) get a placeholder i64 layout — see the
          // emitter's matching fallback for global declarations.
          if (rty.k == SKind::Unit) rty = st(SKind::FInt, 64);
          SInstr i;
          i.k = IKind::RegLoad;
          i.ty = rty;
          i.str_val = Symbol{e->name.id};
          return emit(std::move(i));
        }
        // Top-level let constant: inline the value. If the constant
        // was declared with a bits(N) annotation, emit a fixed-width
        // FBits constant so subsequent uses see the right type.
        auto lit = prog_.let_const_value.find(e->name.id);
        if (lit != prog_.let_const_value.end()) {
          auto wit = prog_.let_const_width.find(e->name.id);
          if (wit != prog_.let_const_width.end() && wit->second > 0) {
            SInstr i;
            i.k = IKind::ConstInt;
            i.ty = st(SKind::FBits, wit->second);
            i.int_val = lit->second;
            return emit(std::move(i));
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
        if (uvr != prog_.union_variant_ref.end() &&
            uvr->second.arity == 0) {
          SInstr mk;
          mk.k = IKind::UnionMake;
          mk.ty = out_->make_union_ty(uvr->second.union_id);
          mk.int_val = uvr->second.tag;
          return emit(std::move(mk));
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
        for (uint32_t i = 0; i < e->n_children; i++) {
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
          SInstr c;
          c.k = IKind::Call;
          c.ty = st(SKind::List);
          c.callee = interner_.intern("sail_list_nil");
          return emit(std::move(c));
        }
        if (name == "Cons" && e->n_children == 2) {
          ValueId h = lower_expr(e->children[0]);
          ValueId t_ = lower_expr(e->children[1]);
          h = coerce(h, st(SKind::FInt, 64));
          SInstr c;
          c.k = IKind::Call;
          c.ty = st(SKind::List);
          c.callee = interner_.intern("sail_list_cons");
          c.args = {h, t_};
          return emit(std::move(c));
        }
        if ((name == "head" || name == "list_head") && e->n_children == 1) {
          ValueId l = lower_expr(e->children[0]);
          SInstr c;
          c.k = IKind::Call;
          c.ty = st(SKind::FInt, 64);
          c.callee = interner_.intern("sail_list_head");
          c.args = {l};
          return emit(std::move(c));
        }
        if ((name == "tail" || name == "list_tail") && e->n_children == 1) {
          ValueId l = lower_expr(e->children[0]);
          SInstr c;
          c.k = IKind::Call;
          c.ty = st(SKind::List);
          c.callee = interner_.intern("sail_list_tail");
          c.args = {l};
          return emit(std::move(c));
        }
        if ((name == "is_empty" || name == "list_is_empty") &&
            e->n_children == 1) {
          ValueId l = lower_expr(e->children[0]);
          SInstr c;
          c.k = IKind::Call;
          c.ty = st(SKind::Bool);
          c.callee = interner_.intern("sail_list_is_empty");
          c.args = {l};
          return emit(std::move(c));
        }
        if ((name == "list_length" || name == "length_list") &&
            e->n_children == 1) {
          // Disambiguate from `length` of a bitvector — only route to
          // sail_list_length when the arg actually has list type.
          ValueId l = lower_expr(e->children[0]);
          SInstr c;
          c.k = IKind::Call;
          c.ty = st(SKind::FInt, 64);
          c.callee = interner_.intern("sail_list_length");
          c.args = {l};
          return emit(std::move(c));
        }
        // Bitvector concat: a @ b. Result width = width(a) + width(b).
        if (name == "@" && e->n_children == 2) {
          ValueId a = lower_expr(e->children[0]);
          ValueId b = lower_expr(e->children[1]);
          SType ta = value_ty_for(a);
          SType tb = value_ty_for(b);
          uint32_t wa = ta.k == SKind::FBits ? ta.width : 64;
          uint32_t wb = tb.k == SKind::FBits ? tb.width : 64;
          uint32_t wr = wa + wb;
          // Zero-extend each operand to the result width.
          SInstr za;
          za.k = IKind::ZExt;
          za.ty = st(SKind::FBits, wr);
          za.args = {a};
          ValueId za_v = emit(std::move(za));
          SInstr zb;
          zb.k = IKind::ZExt;
          zb.ty = st(SKind::FBits, wr);
          zb.args = {b};
          ValueId zb_v = emit(std::move(zb));
          // shamt = wb
          ValueId shamt = emit_const_int(int64_t(wb), wr);
          SInstr sh;
          sh.k = IKind::Shl;
          sh.ty = st(SKind::FBits, wr);
          sh.args = {za_v, shamt};
          ValueId shifted = emit(std::move(sh));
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
              for (uint32_t alt : oit->second) {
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
          ValueId a = lower_expr(e->children[0]);
          a = coerce(a, st(SKind::Bool));
          ValueId b = lower_expr(e->children[1]);
          b = coerce(b, st(SKind::Bool));
          SInstr i;
          i.k = (name == "&&") ? IKind::And : IKind::Or;
          i.ty = st(SKind::Bool);
          i.args = {a, b};
          return emit(std::move(i));
        }
        if (is_known_arith_op(name) && e->n_children == 2 && !dispatch_via_overload) {
          ValueId a = lower_expr(e->children[0]);
          ValueId b = lower_expr(e->children[1]);
          // String concatenation: `^` on string operands lowers to a
          // runtime call rather than a bitwise xor.
          if (name == "^" &&
              (value_ty_for(a).k == SKind::Str ||
               value_ty_for(b).k == SKind::Str)) {
            SInstr c;
            c.k = IKind::Call;
            c.ty = st(SKind::Str);
            c.callee = interner_.intern("sail_string_concat");
            c.args = {a, b};
            return emit(std::move(c));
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
          uint32_t wa = ta.width ? ta.width
                                 : (ta.k == SKind::Bool ? 1 : 64);
          uint32_t wb = tb.width ? tb.width
                                 : (tb.k == SKind::Bool ? 1 : 64);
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
          SInstr i;
          i.ty = rty;
          if (name == "+") i.k = IKind::Add;
          else if (name == "-") i.k = IKind::Sub;
          else if (name == "*") i.k = IKind::Mul;
          else if (name == "/") i.k = IKind::SDiv;
          else if (name == "%") i.k = IKind::SRem;
          else if (name == "&") i.k = IKind::And;
          else if (name == "|") i.k = IKind::Or;
          else if (name == "^") i.k = IKind::Xor;
          else if (name == "<<") i.k = IKind::Shl;
          else if (name == ">>") i.k = IKind::LShr;
          else if (name == ">>>") i.k = IKind::AShr;
          i.args = {a, b};
          return emit(std::move(i));
        }
        if (is_known_cmp_op(name) && e->n_children == 2) {
          ValueId a = lower_expr(e->children[0]);
          ValueId b = lower_expr(e->children[1]);
          // String equality / inequality: dispatch to a runtime helper
          // because the SSA values are pointers to NUL-terminated bytes.
          if ((name == "==" || name == "!=") &&
              (value_ty_for(a).k == SKind::Str ||
               value_ty_for(b).k == SKind::Str)) {
            SInstr c;
            c.k = IKind::Call;
            c.callee = interner_.intern("sail_string_eq");
            c.ty = st(SKind::FInt, 32);
            c.args = {a, b};
            ValueId raw = emit(std::move(c));
            // Compare the i32 result against 0 to get an i1.
            ValueId zero = emit_const_int(0, 32);
            SInstr cmp;
            cmp.k = (name == "==") ? IKind::ICmpNe : IKind::ICmpEq;
            cmp.ty = st(SKind::Bool);
            cmp.args = {raw, zero};
            return emit(std::move(cmp));
          }
          // Coerce both operands to a common type. Pick the wider one
          // so we don't lose information.
          SType ta = value_ty_for(a);
          SType tb = value_ty_for(b);
          uint32_t wa = ta.width ? ta.width : (ta.k == SKind::Bool ? 1 : 64);
          uint32_t wb = tb.width ? tb.width : (tb.k == SKind::Bool ? 1 : 64);
          uint32_t w = wa > wb ? wa : wb;
          SType common = (ta.k == SKind::FBits || tb.k == SKind::FBits)
                             ? st(SKind::FBits, w)
                             : st(SKind::FInt, w);
          a = coerce(a, common);
          b = coerce(b, common);
          SInstr i;
          i.ty = st(SKind::Bool);
          if (name == "==") i.k = IKind::ICmpEq;
          else if (name == "!=") i.k = IKind::ICmpNe;
          else if (name == "<" || name == "<_s") i.k = IKind::ICmpSLt;
          else if (name == "<=" || name == "<=_s") i.k = IKind::ICmpSLe;
          else if (name == ">" || name == ">_s") i.k = IKind::ICmpSGt;
          else if (name == ">=" || name == ">=_s") i.k = IKind::ICmpSGe;
          else if (name == "<_u") i.k = IKind::ICmpULt;
          else if (name == "<=_u") i.k = IKind::ICmpULe;
          else if (name == ">_u") i.k = IKind::ICmpUGt;
          else if (name == ">=_u") i.k = IKind::ICmpUGe;
          i.args = {a, b};
          return emit(std::move(i));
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
          uint32_t w = (xt.k == SKind::FBits) ? xt.width
                                              : (xt.k == SKind::Bool ? 1 : 64);
          SType rty = (xt.k == SKind::Bool) ? st(SKind::Bool)
                       : st(SKind::FBits, w);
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
             name == "Cons" || name == "Ok" || name == "Err" ||
             name == "head" || name == "tail" || name == "list_length" ||
             name == "vector_init" || name == "internal_error" ||
             name == "sail_assert" || name == "assert") &&
            prog_.union_variant_ref.find(e->name.id) ==
                prog_.union_variant_ref.end()) {
          for (uint32_t i = 0; i < e->n_children; i++)
            lower_expr(e->children[i]);
          return emit_const_int(0);
        }
        // Bitvector built-ins lowered inline.
        // bool_bit / bit_bool: Sail prelude mapping between bool and
        // bits(1). Inlined at the SIR level so we don't need a runtime
        // helper. bool_bit(true) = 0b1, bool_bit(false) = 0b0;
        // bit_bool(0b1) = true, bit_bool(0b0) = false.
        if ((name == "bool_bit" || name == "bool_to_bit") &&
            e->n_children == 1) {
          ValueId v = lower_expr(e->children[0]);
          v = coerce(v, st(SKind::Bool));
          // ZExt bool -> bits(1).
          return emit_op(IKind::ZExt, st(SKind::FBits, 1), {v});
        }
        if ((name == "bit_bool" || name == "bit_to_bool") &&
            e->n_children == 1) {
          ValueId v = lower_expr(e->children[0]);
          // bits(1) is already an i1 in our SIR; just compare against 1.
          SType vt = value_ty_for(v);
          ValueId one = emit_const_int(1, vt.width ? vt.width : 1);
          return emit_op(IKind::ICmpEq, st(SKind::Bool), {v, one});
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
        if (name == "to_bits" && e->n_children == 2 &&
            e->children[0] &&
            e->children[0]->kind == ExprKind::IntLit) {
          uint32_t w = uint32_t(e->children[0]->int_val);
          if (w == 0 || w > 64) w = 64;
          ValueId v = lower_expr(e->children[1]);
          // coerce to FBits(w).
          return coerce(v, st(SKind::FBits, w));
        }
        // length(bv) for fixed-width bits is a compile-time constant.
        // For other (Vector / dynamic) inputs we still know it for the
        // fixed-vector case from value_ty_for.
        if (name == "length" && e->n_children == 1) {
          ValueId v = lower_expr(e->children[0]);
          SType vt = value_ty_for(v);
          int64_t len = 0;
          if (vt.k == SKind::FBits) len = int64_t(vt.width);
          else if (vt.k == SKind::Vector) len = int64_t(vt.width);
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
          // Sail accepts both `zero_extend(bv)` (with implicit width
          // from context) and `zero_extend(bv, n)` where n is an
          // int literal target width. The value is the FIRST arg
          // unless we have a single arg (where the value is also the
          // first/last). When the second arg is an int literal, take
          // the explicit width.
          ValueId v = lower_expr(e->children[0]);
          SType vt = value_ty_for(v);
          uint32_t target_w = 0;
          if (e->n_children >= 2 && e->children[1] &&
              e->children[1]->kind == ExprKind::IntLit) {
            target_w = uint32_t(e->children[1]->int_val);
          }
          if (target_w == 0 && e->type) {
            SType tt = lower_type_into(out_, static_cast<Type *>(e->type));
            if (tt.k == SKind::FBits) target_w = tt.width;
          }
          if (target_w == 0) target_w = 64;
          if (vt.k == SKind::FBits && target_w > vt.width) {
            SInstr ext;
            ext.k = is_sign ? IKind::SExt : IKind::ZExt;
            ext.ty = st(SKind::FBits, target_w);
            ext.args = {v};
            return emit(std::move(ext));
          }
          return v;
        }
        if ((name == "truncate" || name == "sail_truncate") &&
            e->n_children >= 1) {
          ValueId v = lower_expr(e->children[0]);
          uint32_t target_w = 0;
          if (e->n_children >= 2 &&
              e->children[1]->kind == ExprKind::IntLit) {
            target_w = uint32_t(e->children[1]->int_val);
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
          auto uinfo_it = out_->union_info.find(uref.union_id);
          const std::vector<SType> *expected_tys = nullptr;
          if (uinfo_it != out_->union_info.end() &&
              size_t(uref.tag) < uinfo_it->second.size()) {
            expected_tys = &uinfo_it->second[size_t(uref.tag)];
          }
          std::vector<ValueId> vals;
          vals.reserve(e->n_children);
          for (uint32_t i = 0; i < e->n_children; i++) {
            ValueId v = lower_expr(e->children[i]);
            // Coerce numeric payload fields to the variant's declared
            // SIR type so e.g. an int literal supplied for a bits(N)
            // payload gets a width-correct ZExt/Trunc inserted now,
            // before codegen sees a width mismatch.
            if (expected_tys && i < expected_tys->size()) {
              const SType &want = (*expected_tys)[i];
              if (want.k == SKind::FBits || want.k == SKind::FInt ||
                  want.k == SKind::Bool) {
                v = coerce(v, want);
              }
            }
            vals.push_back(v);
          }
          SInstr mk;
          mk.k = IKind::UnionMake;
          mk.ty = out_->make_union_ty(uref.union_id);
          mk.int_val = uref.tag;
          mk.args = std::move(vals);
          return emit(std::move(mk));
        }
        // Overload resolution: if `name` is an overload set, pick the
        // first alternative whose first param type matches the call's
        // first arg SIR type. Falls back to the first alternative if
        // nothing matches. We rewrite e->name and re-enter the
        // funcs_by_name lookup below.
        uint32_t resolved_id = e->name.id;
        {
          auto oit = prog_.overloads.find(e->name.id);
          if (oit != prog_.overloads.end() && !oit->second.empty()) {
            // Compute the first arg's SIR type by lowering it once.
            // Walk the children to find a representative arg type.
            SType first_arg_ty = st(SKind::Unit);
            if (e->n_children > 0) {
              ValueId v0 = lower_expr(e->children[0]);
              first_arg_ty = value_ty_for(v0);
              // Note: lower_expr emits instructions; we'll rely on
              // value-numbering and let the chosen alternative use the
              // same value at the actual call.
              (void)v0;
            }
            uint32_t pick = oit->second[0];
            for (uint32_t alt_id : oit->second) {
              auto fit = prog_.globals.find(alt_id);
              if (fit == prog_.globals.end() || !fit->second ||
                  fit->second->kind != TypeKind::Fn) continue;
              const Type *fn = fit->second;
              if (fn->n_children == 0) continue;
              SType pty = lower_type_into(out_, fn->children[0]);
              // For tuple-shaped param sigs, walk past any leading
              // Unknown elements — those come from `implicit('n)`
              // params lowering to TypeKind::Unknown — and peek at
              // the first source-visible param. Without this skip,
              // every overload alternative whose first param is
              // implicit appears identical (Unknown), and the
              // picker falls back to the first alternative
              // regardless of which one actually matches the
              // call's first arg.
              if (pty.k == SKind::Tuple && pty.n_elems > 0) {
                uint32_t off = 0;
                while (off < pty.n_elems && pty.elems[off].k == SKind::Unit)
                  off++;
                if (off < pty.n_elems) pty = pty.elems[off];
                else pty = pty.elems[0];
              }
              if (pty.k == first_arg_ty.k &&
                  (pty.width == 0 || first_arg_ty.width == 0 ||
                   pty.width == first_arg_ty.width)) {
                // Tuple-typed args (structs like GPRRef vs MemRef)
                // additionally need their struct_name_id to match.
                if (pty.k == SKind::Tuple &&
                    pty.struct_name_id != first_arg_ty.struct_name_id &&
                    pty.struct_name_id != 0 &&
                    first_arg_ty.struct_name_id != 0) {
                  continue;
                }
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
              for (uint32_t i = 0; i < fnt->n_children; i++) {
                const Type *cty = fnt->children[i];
                SType pty = lower_type_into(out_, cty);
                // For polymorphic-width Bits (\`bits('n)\` with no
                // concrete width on the source TypeNode), don't push
                // the i64-default-widened version as the expected
                // type — it would force every BitsLit arg up to
                // bits(64) and break specialization on the natural
                // literal width.
                if (cty && cty->kind == TypeKind::Bits && cty->width == 0) {
                  pty = st(SKind::Unit);  // sentinel: no expected
                }
                expected_param_tys.push_back(pty);
              }
            }
          }
          std::vector<ValueId> args;
          std::vector<SType> arg_tys;
          for (uint32_t i = 0; i < e->n_children; i++) {
            bool pushed = false;
            if (i < expected_param_tys.size()) {
              expected_ty_stack_.push_back(expected_param_tys[i]);
              pushed = true;
            }
            ValueId v = lower_expr(e->children[i]);
            if (pushed) expected_ty_stack_.pop_back();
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
              auto sig_pi = [&](uint32_t i) -> const TypeNode * {
                if (fn_tn->n_children == 1 && fn_tn->children[0] &&
                    fn_tn->children[0]->kind == TypeNodeKind::Tuple) {
                  const TypeNode *t = fn_tn->children[0];
                  return i < t->n_children ? t->children[i] : nullptr;
                }
                return i < fn_tn->n_children ? fn_tn->children[i] : nullptr;
              };
              std::unordered_map<uint32_t, int64_t> saved = typevar_bindings_;
              typevar_bindings_.clear();
              bool any_bound = false;
              uint32_t implicit_off = 0;
              // Count leading implicit params so we can skip them
              // when matching call args to source params (call args
              // exclude implicits, source params include them).
              for (uint32_t k = 0;; k++) {
                const TypeNode *pk = sig_pi(k);
                if (!pk || pk->kind != TypeNodeKind::Implicit) break;
                if (pk->width_nexp &&
                    pk->width_nexp->kind == NExpKind::Var &&
                    pk->width_nexp->name.valid()) {
                  // The implicit param's typevar will get bound by
                  // a later non-implicit param (e.g. bits('n)
                  // arg) — skip for now.
                }
                implicit_off++;
              }
              for (uint32_t i = 0; i < e->n_children; i++) {
                const TypeNode *pt = sig_pi(i + implicit_off);
                Expr *arg_e = e->children[i];
                if (!pt) continue;
                // Source 1: int literal arg paired with `int('n)` etc.
                if (arg_e && arg_e->kind == ExprKind::IntLit &&
                    (pt->kind == TypeNodeKind::IntLit ||
                     pt->kind == TypeNodeKind::Atom ||
                     pt->kind == TypeNodeKind::Range) &&
                    pt->width_nexp &&
                    pt->width_nexp->kind == NExpKind::Var &&
                    pt->width_nexp->name.valid()) {
                  typevar_bindings_[pt->width_nexp->name.id] = arg_e->int_val;
                  any_bound = true;
                }
                // Source 2: bits('n) param with FBits-typed arg.
                if (pt->kind == TypeNodeKind::Bits && pt->width_nexp &&
                    pt->width_nexp->kind == NExpKind::Var &&
                    pt->width_nexp->name.valid() &&
                    i < arg_tys.size() &&
                    arg_tys[i].k == SKind::FBits && arg_tys[i].width > 0) {
                  typevar_bindings_[pt->width_nexp->name.id] = arg_tys[i].width;
                  any_bound = true;
                }
              }
              if (any_bound) {
                // Evaluate the return type. Two shapes:
                //   * Bits(width_nexp) -> FBits(w)
                //   * Tuple(...) -> Tuple of evaluated elements
                const TypeNode *rt = fn_tn->result;
                auto eval_one = [&](const TypeNode *tn,
                                    SType *out_st) -> bool {
                  if (!tn) return false;
                  if (tn->kind == TypeNodeKind::Bool) {
                    *out_st = st(SKind::Bool);
                    return true;
                  }
                  if (tn->kind == TypeNodeKind::Bits && tn->width_nexp) {
                    int64_t w = 0;
                    if (eval_nexp(tn->width_nexp, &w) && w > 0 &&
                        w <= 4096) {
                      *out_st = st(SKind::FBits, uint32_t(w));
                      return true;
                    }
                    return false;
                  }
                  if (tn->kind == TypeNodeKind::Bits && tn->bits_width) {
                    *out_st = st(SKind::FBits, uint32_t(tn->bits_width));
                    return true;
                  }
                  if (tn->kind == TypeNodeKind::Bool) {
                    *out_st = st(SKind::Bool);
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
                  for (uint32_t i = 0; i < rt->n_children; i++) {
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
            if (rit != spec_return_ty_.end()) ret_ty = rit->second;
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
              ret_ty = infer_body_return_type(callee_fd->body, arg_tys, callee_fd);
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
            if (rit2 != spec_return_ty_.end()) ret_ty = rit2->second;
          }
          SInstr c;
          c.k = IKind::Call;
          c.callee = interner_.intern(mangled);
          c.ty = ret_ty;
          c.args = std::move(args);
          ValueId call_result = emit(std::move(c));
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
            SInstr extv;
            extv.k = IKind::TupleField;
            extv.args = {call_result};
            extv.int_val = 0;
            extv.ty = user_ty;
            ValueId value = emit(std::move(extv));
            SInstr extp;
            extp.k = IKind::TupleField;
            extp.args = {call_result};
            extp.int_val = 1;
            extp.ty = st(SKind::FInt, 64);
            ValueId callee_payload = emit(std::move(extp));
            SInstr exts;
            exts.k = IKind::TupleField;
            exts.args = {call_result};
            exts.int_val = 2;
            exts.ty = st(SKind::FInt, 64);
            ValueId status = emit(std::move(exts));
            ValueId zero = emit_const_int(0, 64);
            SInstr cmp;
            cmp.k = IKind::ICmpNe;
            cmp.ty = st(SKind::Bool);
            cmp.args = {status, zero};
            ValueId cond = emit(std::move(cmp));
            uint32_t bb_err = cur_->fresh_block();
            uint32_t bb_cont = cur_->fresh_block();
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
        // Map Sail names to runtime names for builtins.
        Symbol callee;
        if (name == "print_endline")
          callee = interner_.intern("sail_print_endline");
        else if (name == "prerr_endline")
          callee = interner_.intern("sail_prerr_endline");
        else if (name == "print")
          callee = interner_.intern("sail_print");
        else if (name == "prerr")
          callee = interner_.intern("sail_prerr");
        else if (name == "print_int")
          callee = interner_.intern("sail_print_int");
        else if (name == "print_bits" && e->n_children == 1) {
          // sail_print_bits(zext_to_i64(val), width)
          ValueId arg = lower_expr(e->children[0]);
          // Use the value-id's recorded type (more reliable than
          // peeking at the last instruction, which may be unrelated
          // for cached/let-bound values).
          uint32_t width = 64;
          SType at = value_ty_for(arg);
          if (at.k == SKind::FBits && at.width) width = at.width;
          // ZExt to i64.
          ValueId zarg = arg;
          if (width < 64) {
            zarg = emit_op(IKind::ZExt, st(SKind::FInt, 64), {arg});
          }
          ValueId wval = emit_const_int(int64_t(width), 32);
          SInstr c;
          c.k = IKind::Call;
          c.callee = interner_.intern("sail_print_bits");
          c.ty = st(SKind::Unit);
          c.args = {zarg, wval};
          return emit(std::move(c));
        }
        else if ((name == "string_of_bits" || name == "BitStr" ||
                  name == "bits_str") && e->n_children == 1) {
          ValueId arg = lower_expr(e->children[0]);
          SType vt = value_ty_for(arg);
          uint32_t width = (vt.k == SKind::FBits && vt.width) ? vt.width : 64;
          ValueId zarg = arg;
          if (vt.k == SKind::FBits && width < 64) {
            zarg = emit_op(IKind::ZExt, st(SKind::FInt, 64), {arg});
          }
          ValueId wval = emit_const_int(int64_t(width), 32);
          SInstr c;
          c.k = IKind::Call;
          c.callee = interner_.intern("sail_string_of_bits");
          c.ty = st(SKind::Str);
          c.args = {zarg, wval};
          return emit(std::move(c));
        }
        else if (name == "dec_str" && e->n_children == 1) {
          ValueId arg = lower_expr(e->children[0]);
          arg = coerce(arg, st(SKind::FInt, 64));
          SInstr c;
          c.k = IKind::Call;
          c.callee = interner_.intern("sail_dec_str");
          c.ty = st(SKind::Str);
          c.args = {arg};
          return emit(std::move(c));
        }
        else if (name == "hex_str" && e->n_children == 1) {
          ValueId arg = lower_expr(e->children[0]);
          arg = coerce(arg, st(SKind::FInt, 64));
          SInstr c;
          c.k = IKind::Call;
          c.callee = interner_.intern("sail_hex_str");
          c.ty = st(SKind::Str);
          c.args = {arg};
          return emit(std::move(c));
        }
        else
          callee = e->name;

        std::vector<ValueId> args;
        for (uint32_t i = 0; i < e->n_children; i++)
          args.push_back(lower_expr(e->children[i]));
        SInstr i;
        i.k = IKind::Call;
        i.callee = callee;
        i.args = std::move(args);
        // Prefer the callee's declared signature for the result type;
        // fall back to sema's inferred expression type. The signature is
        // authoritative because sema's permissive elaborator may not have
        // resolved every operator/builtin. Use lower_type_into so tuple
        // returns get a proper SType::Tuple instead of degrading to Unit.
        i.ty = st(SKind::Unit);
        auto git = prog_.globals.find(e->name.id);
        if (git != prog_.globals.end() && git->second &&
            git->second->kind == TypeKind::Fn) {
          i.ty = lower_type_into(out_, git->second->result);
        } else if (e->type) {
          i.ty = lower_type_into(out_, static_cast<Type *>(e->type));
        }
        return emit(std::move(i));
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
            case TypeNodeKind::Bits:
              annotated_ty = st(SKind::FBits,
                                uint32_t(let_ty->bits_width
                                             ? let_ty->bits_width
                                             : 64));
              break;
            case TypeNodeKind::Int:
              annotated_ty = st(SKind::FInt, 64);
              break;
            case TypeNodeKind::Bool:
              annotated_ty = st(SKind::Bool);
              break;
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
        if (pushed_expected) expected_ty_stack_.pop_back();
        if (pat && pat->kind == PatKind::Var && pat->name.valid()) {
          if (is_var) {
            SType vty = annotated_ty.k != SKind::Unit ? annotated_ty
                                                      : value_ty_for(v);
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
          }
        } else if (e->pat && e->pat->kind == PatKind::Tuple) {
          // let (a, b, ...) = e — extract each element by index.
          SType vty = value_ty_for(v);
          for (uint32_t i = 0; i < e->pat->n_children; i++) {
            Pattern *cp = e->pat->children[i];
            if (!cp || !cp->name.valid()) continue;
            SInstr ext;
            ext.k = IKind::TupleField;
            ext.args = {v};
            ext.int_val = int64_t(i);
            ext.ty = (vty.k == SKind::Tuple && i < vty.n_elems)
                         ? vty.elems[i]
                         : st(SKind::FInt, 64);
            ValueId fv = emit(std::move(ext));
            locals_[cp->name.id] = fv;
          }
        }
        if (e->body) return lower_expr(e->body);
        return kInvalidValue;
      }
      case ExprKind::Return: {
        ValueId v = e->value ? lower_expr(e->value) : kInvalidValue;
        SInstr ret;
        ret.k = IKind::Ret;
        ret.ty = cur_->return_ty;
        if (v != kInvalidValue && cur_->return_ty.k != SKind::Unit)
          ret.args.push_back(v);
        cur_->instrs.push_back(std::move(ret));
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
            if (rty.k == SKind::Unit) rty = st(SKind::FInt, 64);
            ValueId rhs2 = rhs;
            SType src_ty = value_ty_for(rhs);
            if (src_ty.k == SKind::Unit) {
              rhs2 = emit_const_int(0, rty.width ? rty.width : 64);
            } else {
              rhs2 = coerce(rhs, rty);
            }
            SInstr i;
            i.k = IKind::RegStore;
            i.ty = rty;
            i.args = {rhs2};
            i.str_val = Symbol{lhs->name.id};
            cur_->instrs.push_back(std::move(i));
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
            uint32_t base_id = lhs->value->name.id;
            ValueId base_val = kInvalidValue;
            SType base_ty;
            enum { kReg, kMut, kImm } sink_kind = kImm;
            ValueId mut_slot = kInvalidValue;
            if (prog_.registers.find(base_id) != prog_.registers.end()) {
              base_ty = lower_type_into(out_, prog_.registers.at(base_id));
              SInstr ld;
              ld.k = IKind::RegLoad;
              ld.ty = base_ty;
              ld.str_val = Symbol{base_id};
              base_val = emit(std::move(ld));
              sink_kind = kReg;
            } else {
              auto mit = mutables_.find(base_id);
              if (mit != mutables_.end()) {
                base_ty = mit->second.ty;
                base_val = emit_load(mit->second.slot, base_ty);
                mut_slot = mit->second.slot;
                sink_kind = kMut;
              } else {
                auto lit = locals_.find(base_id);
                if (lit == locals_.end()) return kInvalidValue;
                base_val = lit->second;
                base_ty = value_ty_for(base_val);
                sink_kind = kImm;
              }
            }
            if (base_ty.k != SKind::FBits) return kInvalidValue;
            int32_t hi, lo;
            uint32_t total_w;
            std::tie(hi, lo, total_w) = bf_it->second;
            uint32_t slice_w = uint32_t(hi - lo + 1);
            uint64_t mask = (slice_w >= 64) ? ~uint64_t(0)
                                            : ((uint64_t(1) << slice_w) - 1);
            uint64_t shifted_mask = mask << lo;
            uint64_t cleared_mask = ~shifted_mask;
            ValueId cm = emit_const_int(int64_t(cleared_mask), base_ty.width);
            SInstr a1;
            a1.k = IKind::And;
            a1.ty = base_ty;
            a1.args = {base_val, cm};
            ValueId cleared = emit(std::move(a1));
            ValueId rhs_w = coerce(rhs, base_ty);
            ValueId mc = emit_const_int(int64_t(mask), base_ty.width);
            SInstr a2;
            a2.k = IKind::And;
            a2.ty = base_ty;
            a2.args = {rhs_w, mc};
            ValueId masked = emit(std::move(a2));
            ValueId shamt = emit_const_int(lo, base_ty.width);
            SInstr s1;
            s1.k = IKind::Shl;
            s1.ty = base_ty;
            s1.args = {masked, shamt};
            ValueId shifted = emit(std::move(s1));
            SInstr o1;
            o1.k = IKind::Or;
            o1.ty = base_ty;
            o1.args = {cleared, shifted};
            ValueId merged = emit(std::move(o1));
            if (sink_kind == kReg) {
              SInstr st_;
              st_.k = IKind::RegStore;
              st_.ty = base_ty;
              st_.args = {merged};
              st_.str_val = Symbol{base_id};
              cur_->instrs.push_back(std::move(st_));
            } else if (sink_kind == kMut) {
              emit_store(mut_slot, merged, base_ty);
            } else {
              locals_[base_id] = merged;
            }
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
          uint32_t base_id = lhs->value->name.id;
          uint32_t field_name_id = lhs->name.id;
          // Resolve the base value and its tuple type, plus a writeback
          // closure that stores an updated tuple value back to wherever
          // the base lives.
          ValueId base_val = kInvalidValue;
          SType base_ty;
          enum { kReg, kMut, kImm } sink_kind = kImm;
          ValueId mut_slot = kInvalidValue;
          if (prog_.registers.find(base_id) != prog_.registers.end()) {
            base_ty = lower_type_into(out_, prog_.registers.at(base_id));
            SInstr ld;
            ld.k = IKind::RegLoad;
            ld.ty = base_ty;
            ld.str_val = Symbol{base_id};
            base_val = emit(std::move(ld));
            sink_kind = kReg;
          } else {
            auto mit = mutables_.find(base_id);
            if (mit != mutables_.end()) {
              base_ty = mit->second.ty;
              base_val = emit_load(mit->second.slot, base_ty);
              mut_slot = mit->second.slot;
              sink_kind = kMut;
            } else {
              auto lit = locals_.find(base_id);
              if (lit == locals_.end()) return kInvalidValue;
              base_val = lit->second;
              base_ty = value_ty_for(base_val);
              sink_kind = kImm;
            }
          }
          if (base_ty.k != SKind::Tuple || base_ty.struct_name_id == 0) {
            return kInvalidValue;
          }
          auto si_it = prog_.structs.find(base_ty.struct_name_id);
          if (si_it == prog_.structs.end()) return kInvalidValue;
          const StructInfo &si = si_it->second;
          auto fi = si.field_index.find(field_name_id);
          if (fi == si.field_index.end()) return kInvalidValue;
          uint32_t fidx = fi->second;
          // Extract every field, override the one being assigned.
          std::vector<ValueId> vals(si.field_names.size(), kInvalidValue);
          std::vector<SType> elem_tys;
          for (uint32_t i = 0; i < si.field_names.size(); i++) {
            SInstr ext;
            ext.k = IKind::TupleField;
            ext.args = {base_val};
            ext.int_val = int64_t(i);
            ext.ty = (i < base_ty.n_elems) ? base_ty.elems[i]
                                           : st(SKind::FInt, 64);
            vals[i] = emit(std::move(ext));
            elem_tys.push_back(ext.ty);
          }
          SType field_ty = elem_tys[fidx];
          ValueId new_val = coerce(rhs, field_ty);
          vals[fidx] = new_val;
          SType tt = out_->make_tuple_ty(elem_tys);
          tt.struct_name_id = base_ty.struct_name_id;
          SInstr mk;
          mk.k = IKind::MakeTuple;
          mk.ty = tt;
          mk.args = vals;
          ValueId updated = emit(std::move(mk));
          // Write back.
          if (sink_kind == kReg) {
            SInstr st_;
            st_.k = IKind::RegStore;
            st_.ty = tt;
            st_.args = {updated};
            st_.str_val = Symbol{base_id};
            cur_->instrs.push_back(std::move(st_));
          } else if (sink_kind == kMut) {
            emit_store(mut_slot, updated, tt);
          } else {
            // Rebind the immutable local to the updated value. This
            // matches Sail's let-bound semantics for in-place updates.
            locals_[base_id] = updated;
          }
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
          if (bv_ty.k == SKind::FBits) {
            int64_t hi, lo;
            if (lhs->idx_hi && lhs->idx_hi->kind == ExprKind::IntLit) {
              hi = lhs->idx_lo->int_val;
              lo = lhs->idx_hi->int_val;
            } else {
              hi = lo = lhs->idx_lo->int_val;
            }
            if (lo >= 0 && hi >= lo && hi < int64_t(bv_ty.width)) {
              uint32_t slice_w = uint32_t(hi - lo + 1);
              uint64_t mask = (slice_w >= 64) ? ~uint64_t(0)
                                              : ((uint64_t(1) << slice_w) - 1);
              uint64_t shifted_mask = mask << lo;
              uint64_t cleared_mask = ~shifted_mask;
              ValueId cm = emit_const_int(int64_t(cleared_mask), bv_ty.width);
              SInstr a1;
              a1.k = IKind::And;
              a1.ty = bv_ty;
              a1.args = {bv_v, cm};
              ValueId cleared = emit(std::move(a1));
              ValueId rhs_w = coerce(rhs, bv_ty);
              ValueId mc = emit_const_int(int64_t(mask), bv_ty.width);
              SInstr a2;
              a2.k = IKind::And;
              a2.ty = bv_ty;
              a2.args = {rhs_w, mc};
              ValueId masked = emit(std::move(a2));
              ValueId shamt = emit_const_int(lo, bv_ty.width);
              SInstr s1;
              s1.k = IKind::Shl;
              s1.ty = bv_ty;
              s1.args = {masked, shamt};
              ValueId shifted = emit(std::move(s1));
              SInstr o1;
              o1.k = IKind::Or;
              o1.ty = bv_ty;
              o1.args = {cleared, shifted};
              ValueId merged = emit(std::move(o1));
              return update_field_chain(lhs->value, merged);
            }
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
            ValueId idx = lower_expr(lhs->idx_lo);
            idx = coerce(idx, st(SKind::FInt, 64));
            SType elem_ty = (base_t.elems && base_t.n_elems > 0)
                                ? base_t.elems[0]
                                : st(SKind::FInt, 64);
            ValueId new_elem = coerce(rhs, elem_ty);
            SInstr upd;
            upd.k = IKind::VecUpdate;
            upd.ty = base_t;
            upd.args = {base_v, idx, new_elem};
            ValueId updated = emit(std::move(upd));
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
            ValueId idx = lower_expr(lhs->idx_lo);
            idx = coerce(idx, st(SKind::FInt, 64));
            SType elem_ty = (vec_ty.elems && vec_ty.n_elems > 0)
                                ? vec_ty.elems[0]
                                : st(SKind::FInt, 64);
            ValueId new_elem = coerce(rhs, elem_ty);
            SInstr upd;
            upd.k = IKind::VecUpdate;
            upd.ty = vec_ty;
            upd.args = {vec_v, idx, new_elem};
            ValueId updated = emit(std::move(upd));
            return update_field_chain(lhs->value, updated);
          }
        }
        // Index assignment: x[i] = rhs for vector-typed bases. We
        // pre-check the base type because the bitvector slice path
        // below also matches Index LHS but expects FBits.
        bool is_vector_base = false;
        if (lhs && lhs->kind == ExprKind::Index && lhs->value &&
            lhs->value->kind == ExprKind::Var && lhs->idx_lo && !lhs->idx_hi) {
          uint32_t bid = lhs->value->name.id;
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
          uint32_t base_id = lhs->value->name.id;
          ValueId base_val = kInvalidValue;
          SType base_ty;
          enum { kReg, kMut, kImm } sink_kind = kImm;
          ValueId mut_slot = kInvalidValue;
          if (prog_.registers.find(base_id) != prog_.registers.end()) {
            base_ty = lower_type_into(out_, prog_.registers.at(base_id));
            SInstr ld;
            ld.k = IKind::RegLoad;
            ld.ty = base_ty;
            ld.str_val = Symbol{base_id};
            base_val = emit(std::move(ld));
            sink_kind = kReg;
          } else {
            auto mit = mutables_.find(base_id);
            if (mit != mutables_.end()) {
              base_ty = mit->second.ty;
              base_val = emit_load(mit->second.slot, base_ty);
              mut_slot = mit->second.slot;
              sink_kind = kMut;
            } else {
              auto lit = locals_.find(base_id);
              if (lit == locals_.end()) return kInvalidValue;
              base_val = lit->second;
              base_ty = value_ty_for(base_val);
              sink_kind = kImm;
            }
          }
          if (base_ty.k != SKind::Vector) return kInvalidValue;
          ValueId idx_v = lower_expr(lhs->idx_lo);
          idx_v = coerce(idx_v, st(SKind::FInt, 64));
          SType elem_ty = (base_ty.elems && base_ty.n_elems > 0)
                              ? base_ty.elems[0]
                              : st(SKind::FInt, 64);
          ValueId new_elem = coerce(rhs, elem_ty);
          SInstr upd;
          upd.k = IKind::VecUpdate;
          upd.ty = base_ty;
          upd.args = {base_val, idx_v, new_elem};
          ValueId updated = emit(std::move(upd));
          if (sink_kind == kReg) {
            SInstr st_;
            st_.k = IKind::RegStore;
            st_.ty = base_ty;
            st_.args = {updated};
            st_.str_val = Symbol{base_id};
            cur_->instrs.push_back(std::move(st_));
          } else if (sink_kind == kMut) {
            emit_store(mut_slot, updated, base_ty);
          } else {
            locals_[base_id] = updated;
          }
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
          if (base_ty.k == SKind::FBits) {
            int64_t hi, lo;
            if (lhs->idx_hi && lhs->idx_hi->kind == ExprKind::IntLit) {
              hi = lhs->idx_lo->int_val;
              lo = lhs->idx_hi->int_val;
            } else {
              hi = lo = lhs->idx_lo->int_val;
            }
            if (lo >= 0 && hi >= lo && hi < int64_t(base_ty.width)) {
              uint32_t slice_w = uint32_t(hi - lo + 1);
              uint64_t mask = (slice_w >= 64) ? ~uint64_t(0)
                                              : ((uint64_t(1) << slice_w) - 1);
              uint64_t shifted_mask = mask << lo;
              uint64_t cleared_mask = ~shifted_mask;
              ValueId cm = emit_const_int(int64_t(cleared_mask), base_ty.width);
              SInstr a1;
              a1.k = IKind::And;
              a1.ty = base_ty;
              a1.args = {base_val, cm};
              ValueId cleared = emit(std::move(a1));
              ValueId rhs_w = coerce(rhs, base_ty);
              ValueId mc = emit_const_int(int64_t(mask), base_ty.width);
              SInstr a2;
              a2.k = IKind::And;
              a2.ty = base_ty;
              a2.args = {rhs_w, mc};
              ValueId masked = emit(std::move(a2));
              ValueId shamt = emit_const_int(lo, base_ty.width);
              SInstr s1;
              s1.k = IKind::Shl;
              s1.ty = base_ty;
              s1.args = {masked, shamt};
              ValueId shifted = emit(std::move(s1));
              SInstr o1;
              o1.k = IKind::Or;
              o1.ty = base_ty;
              o1.args = {cleared, shifted};
              ValueId merged = emit(std::move(o1));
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
          uint32_t base_id = lhs->value->name.id;
          ValueId base_val = kInvalidValue;
          SType base_ty;
          enum { kReg, kMut, kImm } sink_kind = kImm;
          ValueId mut_slot = kInvalidValue;
          if (prog_.registers.find(base_id) != prog_.registers.end()) {
            base_ty = lower_type_into(out_, prog_.registers.at(base_id));
            SInstr ld;
            ld.k = IKind::RegLoad;
            ld.ty = base_ty;
            ld.str_val = Symbol{base_id};
            base_val = emit(std::move(ld));
            sink_kind = kReg;
          } else {
            auto mit = mutables_.find(base_id);
            if (mit != mutables_.end()) {
              base_ty = mit->second.ty;
              base_val = emit_load(mit->second.slot, base_ty);
              mut_slot = mit->second.slot;
              sink_kind = kMut;
            } else {
              auto lit = locals_.find(base_id);
              if (lit == locals_.end()) return kInvalidValue;
              base_val = lit->second;
              base_ty = value_ty_for(base_val);
              sink_kind = kImm;
            }
          }
          if (base_ty.k != SKind::FBits) return kInvalidValue;
          uint32_t total_w = base_ty.width;
          int64_t hi, lo;
          if (lhs->idx_hi && lhs->idx_hi->kind == ExprKind::IntLit) {
            // Sail dec order: bv[hi..lo]
            hi = lhs->idx_lo->int_val;
            lo = lhs->idx_hi->int_val;
          } else {
            hi = lo = lhs->idx_lo->int_val;
          }
          if (lo < 0 || hi < lo || hi >= int64_t(total_w))
            return kInvalidValue;
          uint32_t slice_w = uint32_t(hi - lo + 1);
          // mask = ((1 << slice_w) - 1) << lo  (in total_w bits)
          uint64_t mask = (slice_w >= 64) ? ~uint64_t(0)
                                          : ((uint64_t(1) << slice_w) - 1);
          uint64_t shifted_mask = mask << lo;
          uint64_t cleared_mask = ~shifted_mask;
          // base & cleared_mask
          ValueId cm = emit_const_int(int64_t(cleared_mask), total_w);
          SInstr a1;
          a1.k = IKind::And;
          a1.ty = base_ty;
          a1.args = {base_val, cm};
          ValueId cleared = emit(std::move(a1));
          // (rhs & mask) << lo, in total_w bits
          ValueId rhs_w = coerce(rhs, base_ty);
          ValueId mc = emit_const_int(int64_t(mask), total_w);
          SInstr a2;
          a2.k = IKind::And;
          a2.ty = base_ty;
          a2.args = {rhs_w, mc};
          ValueId masked = emit(std::move(a2));
          ValueId shamt = emit_const_int(lo, total_w);
          SInstr s1;
          s1.k = IKind::Shl;
          s1.ty = base_ty;
          s1.args = {masked, shamt};
          ValueId shifted = emit(std::move(s1));
          // cleared | shifted
          SInstr o1;
          o1.k = IKind::Or;
          o1.ty = base_ty;
          o1.args = {cleared, shifted};
          ValueId merged = emit(std::move(o1));
          // Writeback.
          if (sink_kind == kReg) {
            SInstr st_;
            st_.k = IKind::RegStore;
            st_.ty = base_ty;
            st_.args = {merged};
            st_.str_val = Symbol{base_id};
            cur_->instrs.push_back(std::move(st_));
          } else if (sink_kind == kMut) {
            emit_store(mut_slot, merged, base_ty);
          } else {
            locals_[base_id] = merged;
          }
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
              uint32_t want_arity = lhs->n_children + 1;
              for (uint32_t alt_id : oit->second) {
                auto fit = prog_.globals.find(alt_id);
                if (fit == prog_.globals.end() || !fit->second ||
                    fit->second->kind != TypeKind::Fn) continue;
                const Type *fn = fit->second;
                // Source-level arity is stored in fd->n_params; we
                // use the FunDef directly when available so we see
                // the original count (including implicit params).
                auto fdit = funcs_by_name_.find(alt_id);
                uint32_t src_n = (fdit != funcs_by_name_.end())
                                     ? fdit->second->n_params
                                     : fn->n_children;
                // Setter must (a) have exactly want_arity source
                // params after stripping all leading implicits and
                // (b) return unit.
                uint32_t implicit_n = 0;
                if (fdit != funcs_by_name_.end()) {
                  // Look up the val spec TypeNode to count implicit
                  // params. If we don't have it, assume 0.
                  auto sit = prog_.fn_signature_node.find(alt_id);
                  if (sit != prog_.fn_signature_node.end() &&
                      sit->second &&
                      sit->second->kind == TypeNodeKind::Fn &&
                      sit->second->n_children == 1 &&
                      sit->second->children[0] &&
                      sit->second->children[0]->kind ==
                          TypeNodeKind::Tuple) {
                    const TypeNode *tup = sit->second->children[0];
                    for (uint32_t k = 0; k < tup->n_children &&
                                         tup->children[k] &&
                                         tup->children[k]->kind ==
                                             TypeNodeKind::Implicit;
                         k++) {
                      implicit_n++;
                    }
                  }
                }
                uint32_t effective = src_n - implicit_n;
                if (effective != want_arity) continue;
                // Return unit?
                if (fn->result && fn->result->kind == TypeKind::Unit) {
                  callee_name = Symbol{alt_id};
                  break;
                }
              }
            }
          }
          // Synthesize a new Expr* for the setter call. The Expr
          // nodes leak (parser arena would be cleaner, but the SIR
          // builder doesn't own one) — fine, lowering is one-shot.
          static thread_local uint64_t setter_seq = 0;
          char buf[40];
          std::snprintf(buf, sizeof(buf), "$setter_rhs_%llu",
                        (unsigned long long)(++setter_seq));
          Symbol rhs_sym = interner_.intern(buf);
          locals_[rhs_sym.id] = rhs;
          uint32_t old_n = lhs->n_children;
          Expr **new_args = new Expr *[old_n + 1];
          for (uint32_t i = 0; i < old_n; i++) new_args[i] = lhs->children[i];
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
        for (uint32_t i = 0; i < e->n_children; i++) {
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
        for (uint32_t i = 0; i < e->n_children; i++) {
          ValueId v = lower_expr(e->children[i]);
          vals.push_back(v);
          if (i == 0) ety = value_ty_for(v);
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
        uint32_t struct_id = 0;
        if (!expected_ty_stack_.empty() &&
            expected_ty_stack_.back().k == SKind::Tuple) {
          struct_id = expected_ty_stack_.back().struct_name_id;
        }
        const StructInfo *si = nullptr;
        if (struct_id != 0) {
          auto it = prog_.structs.find(struct_id);
          if (it != prog_.structs.end()) si = &it->second;
        }
        // No surrounding expected type — try to identify the struct by
        // its field set. Match the first registered struct whose field
        // names exactly match (as a set) the literal's field names.
        if (!si) {
          for (const auto &kv : prog_.structs) {
            const StructInfo &cand = kv.second;
            if (cand.field_names.size() != e->n_fields) continue;
            bool all_in = true;
            for (uint32_t i = 0; i < e->n_fields; i++) {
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
          for (uint32_t i = 0; i < e->n_fields; i++) {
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
        for (uint32_t i = 0; i < e->n_fields; i++) {
          auto it = si->field_index.find(e->fields[i].name.id);
          if (it == si->field_index.end()) continue;
          uint32_t fidx = it->second;
          SType expected = (fidx < si->field_types.size())
                               ? lower_type_into(out_, si->field_types[fidx])
                               : st(SKind::Unit);
          bool pushed_inner = false;
          if (expected.k != SKind::Unit) {
            expected_ty_stack_.push_back(expected);
            pushed_inner = true;
          }
          vals[fidx] = lower_expr(e->fields[i].value);
          if (pushed_inner) expected_ty_stack_.pop_back();
        }
        // Fill missing fields and coerce each one to the field's LLVM
        // type so insertvalue gets matching widths.
        std::vector<SType> elem_tys;
        for (size_t i = 0; i < si->field_types.size(); i++) {
          SType etyp = lower_type_into(out_, si->field_types[i]);
          if (etyp.k == SKind::Unit) etyp = st(SKind::FInt, 64);
          elem_tys.push_back(etyp);
          if (vals[i] == kInvalidValue) {
            uint32_t w = etyp.width ? etyp.width : 64;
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
        uint32_t bb_handler = cur_->fresh_block();
        uint32_t bb_join = cur_->fresh_block();
        exn_landing_stack_.push_back({bb_handler, payload_slot});
        ValueId bv = lower_expr(e->body);
        exn_landing_stack_.pop_back();
        emit_br(bb_join);
        // Catch handler block: load the payload, bind catch-pattern
        // variables to it, run the (first) catch arm. Multi-arm
        // dispatch is a follow-up; today's single test uses `_ =>`.
        emit_label(bb_handler);
        ValueId payload = emit_load(payload_slot, st(SKind::FInt, 64));
        for (uint32_t i = 0; i < e->n_arms; i++) {
          MatchArm *a = &e->arms[i];
          if (a->pat) {
            bind_pattern_locals(a->pat, payload, st(SKind::FInt, 64));
          }
        }
        if (e->n_arms > 0 && e->arms[0].body) lower_expr(e->arms[0].body);
        emit_br(bb_join);
        emit_label(bb_join);
        // Try-as-expression value isn't modeled (matches the previous
        // placeholder's behavior — it returned the body's value, which
        // is undefined on the catch path).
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
        if (it == prog_.structs.end()) return base;
        const StructInfo &si = it->second;
        // Extract every field, override the named ones.
        std::vector<ValueId> vals(si.field_names.size(), kInvalidValue);
        std::vector<SType> elem_tys;
        for (uint32_t i = 0; i < si.field_names.size(); i++) {
          SInstr ext;
          ext.k = IKind::TupleField;
          ext.args = {base};
          ext.int_val = int64_t(i);
          ext.ty = (i < bt.n_elems) ? bt.elems[i] : st(SKind::FInt, 64);
          vals[i] = emit(std::move(ext));
          elem_tys.push_back(ext.ty);
        }
        for (uint32_t i = 0; i < e->n_fields; i++) {
          auto fi = si.field_index.find(e->fields[i].name.id);
          if (fi == si.field_index.end()) continue;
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
              int32_t hi, lo;
              uint32_t total_w;
              std::tie(hi, lo, total_w) = bf_it->second;
              uint32_t result_w = uint32_t(hi - lo + 1);
              ValueId shamt = emit_const_int(int64_t(lo), vt.width);
              SInstr sh;
              sh.k = IKind::LShr;
              sh.ty = vt;
              sh.args = {v, shamt};
              ValueId shifted = emit(std::move(sh));
              if (result_w < vt.width) {
                return emit_op(IKind::Trunc, st(SKind::FBits, result_w), {shifted});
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
        if (it == prog_.structs.end()) return emit_const_int(0);
        const StructInfo &si = it->second;
        auto fit = si.field_index.find(e->name.id);
        if (fit == si.field_index.end()) {
          // Field not registered for this struct (could be a union or
          // a not-yet-registered field). Degrade to zero.
          return emit_const_int(0);
        }
        uint32_t idx = fit->second;
        SInstr ext;
        ext.k = IKind::TupleField;
        ext.args = {v};
        ext.int_val = int64_t(idx);
        ext.ty = (idx < vt.n_elems) ? vt.elems[idx] : st(SKind::FInt, 64);
        return emit(std::move(ext));
      }
      case ExprKind::Index: {
        // bv[hi..lo] -> trunc((bv >> lo), hi - lo + 1)
        // bv[i]      -> trunc((bv >> i), 1)
        // vector[i]  -> alloca + store + GEP + load
        ValueId v = lower_expr(e->value);
        SType vt = value_ty_for(v);
        if (vt.k == SKind::Vector && e->idx_lo) {
          // Vector access. Element type is vt.elems[0].
          ValueId idx = lower_expr(e->idx_lo);
          SType ety = (vt.n_elems > 0 && vt.elems)
                          ? vt.elems[0]
                          : st(SKind::FInt, 64);
          SInstr va;
          va.k = IKind::VecAccess;
          va.ty = ety;
          va.args = {v, idx};
          // The original vector value's type is also needed at emit
          // time; the LLVM emitter looks it up via value_ty_[args[0]].
          return emit(std::move(va));
        }
        // Dynamic single-bit access bv[i] on FBits: lower as
        // trunc((bv >> i) & 1, 1). Used by popcount-style loops.
        if (vt.k == SKind::FBits && e->idx_lo && !e->idx_hi &&
            e->idx_lo->kind != ExprKind::IntLit) {
          ValueId idx = lower_expr(e->idx_lo);
          ValueId shamt = coerce(idx, vt);
          SInstr sh;
          sh.k = IKind::LShr;
          sh.ty = vt;
          sh.args = {v, shamt};
          ValueId shifted = emit(std::move(sh));
          ValueId one = emit_const_int(1, vt.width);
          SInstr a;
          a.k = IKind::And;
          a.ty = vt;
          a.args = {shifted, one};
          ValueId masked = emit(std::move(a));
          if (vt.width > 1) {
            return emit_op(IKind::Trunc, st(SKind::FBits, 1), {masked});
          }
          return masked;
        }
        // Phase 3 only handles literal indices for correctness.
        int64_t lo = 0, hi = 0;
        bool ok = false;
        if (e->idx_lo && e->idx_lo->kind == ExprKind::IntLit) {
          if (e->idx_hi && e->idx_hi->kind == ExprKind::IntLit) {
            // Note: in Sail with `default Order dec` the syntax is
            // bv[hi..lo] (high index first). Our parser stores the
            // first index in idx_lo and the second in idx_hi; we treat
            // them as (hi, lo).
            hi = e->idx_lo->int_val;
            lo = e->idx_hi->int_val;
            ok = true;
          } else {
            hi = lo = e->idx_lo->int_val;
            ok = true;
          }
        }
        if (!ok || vt.k != SKind::FBits) return v;
        uint32_t result_w = uint32_t(hi - lo + 1);
        // Shift right by lo
        ValueId shamt = emit_const_int(lo, vt.width);
        SInstr sh;
        sh.k = IKind::LShr;
        sh.ty = vt;
        sh.args = {v, shamt};
        ValueId shifted = emit(std::move(sh));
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
          for (uint32_t i = 0; i < e->n_arms; i++) {
            if (!e->arms[i].body) continue;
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
          if (t.k != SKind::Tuple) return false;
          for (uint32_t i = 0; i < t.n_elems; i++) {
            const SType &e = t.elems[i];
            if (e.k == SKind::Unit) return true;
            if (e.k == SKind::FBits && e.width == 0) return true;
            if (e.k == SKind::FInt && e.width == 0) return true;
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
        if (result_ty.k != SKind::Unit) slot = emit_alloca(result_ty);
        uint32_t bb_join = cur_->fresh_block();
        // Save locals_ so each arm starts with the same scope and
        // bindings introduced inside one arm don't leak into the
        // next — that would create cross-block SSA references that
        // violate dominance.
        auto saved_locals = locals_;
        for (uint32_t i = 0; i < e->n_arms; i++) {
          MatchArm *a = &e->arms[i];
          Pattern *p = a->pat;
          if (!p) continue;
          locals_ = saved_locals;
          uint32_t bb_arm = cur_->fresh_block();
          uint32_t bb_next = cur_->fresh_block();
          ValueId match_cond = test_pattern(p, scrut, scrut_ty);
          emit_cond_br(match_cond, bb_arm, bb_next);
          emit_label(bb_arm);
          bind_pattern_locals(p, scrut, scrut_ty);
          if (a->guard) {
            ValueId g = lower_expr(a->guard);
            uint32_t bb_armbody = cur_->fresh_block();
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
        if (slot != kInvalidValue) return emit_load(slot, result_ty);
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
        uint32_t bb_cond = cur_->fresh_block();
        uint32_t bb_body = cur_->fresh_block();
        uint32_t bb_exit = cur_->fresh_block();
        emit_br(bb_cond);
        emit_label(bb_cond);
        ValueId i_val = emit_load(slot, ity);
        SInstr cmp;
        cmp.k = e->iter_downto ? IKind::ICmpSGe : IKind::ICmpSLe;
        cmp.ty = st(SKind::Bool);
        cmp.args = {i_val, hi};
        ValueId c = emit(std::move(cmp));
        emit_cond_br(c, bb_body, bb_exit);
        emit_label(bb_body);
        // Make the loop variable visible inside the body.
        if (e->iter_name.valid()) {
          mutables_[e->iter_name.id] = {slot, ity};
        }
        lower_expr(e->body);
        // Increment / decrement.
        ValueId cur_i = emit_load(slot, ity);
        SInstr add;
        add.k = e->iter_downto ? IKind::Sub : IKind::Add;
        add.ty = ity;
        add.args = {cur_i, step};
        ValueId next_i = emit(std::move(add));
        emit_store(slot, next_i, ity);
        emit_br(bb_cond);
        emit_label(bb_exit);
        if (e->iter_name.valid()) mutables_.erase(e->iter_name.id);
        return kInvalidValue;
      }
      case ExprKind::While: {
        uint32_t bb_cond = cur_->fresh_block();
        uint32_t bb_body = cur_->fresh_block();
        uint32_t bb_exit = cur_->fresh_block();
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
        uint32_t bb_body = cur_->fresh_block();
        uint32_t bb_exit = cur_->fresh_block();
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
        uint32_t bb_then = cur_->fresh_block();
        uint32_t bb_else = cur_->fresh_block();
        uint32_t bb_join = cur_->fresh_block();
        emit_cond_br(cond, bb_then, bb_else);
        auto saved_locals = locals_;
        // Then block — lower the then-arm BEFORE deciding the slot
        // type, so an Unknown sema-type can be improved by what the
        // body actually produces.
        emit_label(bb_then);
        ValueId tv = lower_expr(e->then_e);
        if (result_ty.k == SKind::Unit && tv != kInvalidValue) {
          SType ttv = value_ty_for(tv);
          if (ttv.k != SKind::Unit) result_ty = ttv;
        }
        if (result_ty.k == SKind::Unit && !expected_ty_stack_.empty() &&
            expected_ty_stack_.back().k != SKind::Unit) {
          result_ty = expected_ty_stack_.back();
        }
        ValueId slot = kInvalidValue;
        if (result_ty.k != SKind::Unit) slot = emit_alloca(result_ty);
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
          ValueId zero = emit_const_int(0, result_ty.width ? result_ty.width
                                                            : 64);
          zero = coerce(zero, result_ty);
          emit_store(slot, zero, result_ty);
        }
        emit_br(bb_join);
        // Restore for the join — neither branch's locals are visible
        // outside the if.
        locals_ = saved_locals;
        emit_label(bb_join);
        if (slot != kInvalidValue) return emit_load(slot, result_ty);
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
        if (target.k == SKind::Unit) target = st(SKind::FInt, 64);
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

}  // namespace

void build_sir(const std::vector<File> &files, const ElaboratedProgram &prog,
               Interner &interner, DiagEngine &diag, SModule *out) {
  (void)files;
  Builder b(prog, interner, diag, out);
  b.build();
}

}  // namespace sail
