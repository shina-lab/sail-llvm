// Monomorphisation cache for the SIR builder. See sir_specialize.h for
// the interface and the rationale for splitting it out from sir_build.cc.

#include "ir/sir_specialize.h"

#include <format>
#include <utility>

#include "ast/ast.h"

namespace sail {

// ---------------------------------------------------------------------------
// lower_type — sema `Type *` → SIR `SType`
//
// Shared between `sir_build.cc` and this file. The bridge collapses sema's
// `TypeKind::Unknown` into `SKind::Unit`, which is the load-bearing
// distinction the SIR builder recovers on demand by walking the source
// `TypeNode` via `prog_.fn_signature_node`. See the curried-hatching-origami
// plan for the full backstory of why we don't collapse `Type` and `SType`.
// ---------------------------------------------------------------------------

SType SpecializationCache::lower_type(const Type *t) {
  SModule *out = out_module_;
  if (!t)
    return st(SKind::Unit);
  switch (t->kind) {
  case TypeKind::Unit:
    return st(SKind::Unit);
  case TypeKind::Bool:
    return st(SKind::Bool);
  case TypeKind::Int: {
    SType ty = st(SKind::FInt, kSailIntWidth);
    ty.struct_name_id = t->struct_name_id;
    return ty;
  }
  case TypeKind::String:
    return st(SKind::Str);
  case TypeKind::Bits:
    return st(SKind::FBits, u32(t->width ? t->width : 64));
  case TypeKind::Tuple: {
    std::vector<SType> elems;
    for (u32 i = 0; i < t->n_children; i++)
      elems.push_back(lower_type(t->children[i]));
    SType st_t = out->make_tuple_ty(std::move(elems));
    st_t.struct_name_id = t->struct_name_id;
    return st_t;
  }
  case TypeKind::Vector: {
    if (t->n_children > 0 && t->children[0]) {
      return out->make_vector_ty(lower_type(t->children[0]),
                                 u32(t->width));
    }
    return st(SKind::Vector, u32(t->width));
  }
  case TypeKind::Union:
    if (t->struct_name_id == option_id_ && t->n_app_args == 1)
      return option_type(lower_type(t->app_args[0]));
    return out->make_union_ty(t->struct_name_id);
  case TypeKind::List:
    if (t->n_children && t->children[0])
      return out->make_list_ty(lower_type(t->children[0]));
    return st(SKind::List);
  default:
    return st(SKind::Unit);
  }
}

// ---------------------------------------------------------------------------
// SpecializationCache
// ---------------------------------------------------------------------------

SpecializationCache::SpecializationCache(const ElaboratedProgram &prog,
                                         Interner &interner,
                                         SModule *out_module)
    : prog_(prog), interner_(interner), out_module_(out_module),
      option_id_(interner.intern("option").id),
      may_throw_funcs_(prog.facts.may_throw_funcs) {
  for (const auto &[name_id, ty] : prog.facts.globals)
    globals_[name_id] = ty;
}

SType SpecializationCache::option_type(SType payload) {
  // Keep the scalar ABI for values that round-trip through the prelude's
  // integer slot. A record, vector, pointer or wider bitvector needs its
  // own typed payload both when building Some and when matching it.
  if (payload.k == SKind::Unit ||
      (is_int_like(payload.k) && payload.width <= kSailIntWidth))
    return out_module_->make_union_ty(option_id_);

  std::string key = "option$";
  append_type_key(key, payload);
  u32 id = interner_.intern(key).id;
  if (option_instances_.insert(id).second) {
    // Use the actual tags: an explicit option declaration may have
    // assigned different tags from those of the implicit prelude.
    const auto &variants = prog_.unions.at(option_id_).variants;
    auto &layout = out_module_->union_info[id];
    layout.resize(variants.size());
    Symbol some = interner_.intern("Some");
    for (size_t tag = 0; tag < variants.size(); tag++)
      if (variants[tag].name == some)
        layout[tag] = {payload};
  }
  return out_module_->make_union_ty(id);
}

bool SpecializationCache::signature_is_concrete(FunDef *fd) const {
  auto it = globals_.find(fd->name.id);
  if (it == globals_.end() || !it->second ||
      it->second->kind != TypeKind::Fn) {
    return false;
  }
  const Type *fnt = it->second;
  for (u32 i = 0; i < fnt->n_children; i++) {
    const Type *c = fnt->children[i];
    if (!c || c->kind == TypeKind::Unknown || c->kind == TypeKind::Implicit)
      return false;
  }
  // Return type may be Unknown — we can default it to Unit and let body
  // inference fix it later. Only the parameters need to be concrete to
  // consider this a monomorphic root.
  return true;
}

void SpecializationCache::enqueue_from_signature(FunDef *fd,
                                                 SType ret_override) {
  std::vector<SType> params;
  SType ret = st(SKind::Unit);
  auto it = globals_.find(fd->name.id);
  if (it != globals_.end() && it->second &&
      it->second->kind == TypeKind::Fn) {
    const Type *fnt = it->second;
    for (u32 i = 0; i < fnt->n_children; i++) {
      SType pty = lower_type(fnt->children[i]);
      if (pty.k == SKind::Unit)
        continue;
      params.push_back(pty);
    }
    ret = lower_type(fnt->result);
  }
  // Caller-supplied return type wins when the signature's declared
  // return collapsed to Unit / a tuple-of-unit (because the global
  // Type was Unknown or carried Tuple-of-Unknown elements, typically
  // a clause-merged function that inherited no annotation). Without
  // this the spec would be cached with the wrong shape and every
  // call site that hits the cache would treat the body's value as
  // unit-of-tuple.
  auto ret_is_default = [](const SType &t) {
    if (t.k == SKind::Unit)
      return true;
    if (t.k == SKind::Tuple) {
      for (u32 i = 0; i < t.n_elems; i++) {
        const SType &e = t.elems[i];
        if (e.k == SKind::Unit)
          return true;
        if ((e.k == SKind::FBits || e.k == SKind::FInt) && e.width == 0)
          return true;
      }
    }
    return false;
  };
  if (ret_override.k != SKind::Unit && ret_is_default(ret))
    ret = ret_override;
  // Sail represents `(A, B) -> C` as `Fn{Tuple{A,B}}` — i.e. one tuple
  // parameter — but the function definition has two source params. Unwrap
  // the tuple to match the call-site shape so the generated default spec
  // has the same number of LLVM parameters as call-driven specs (and so
  // call-site specs hit the cache). Skip the unwrap when params[0] is a
  // *named struct* (has struct_name_id) — that's a real one-arg function
  // whose single param happens to be a struct, not the Sail tuple wrapper.
  if (params.size() == 1 && params[0].k == SKind::Tuple &&
      params[0].struct_name_id == 0 && params[0].n_elems == fd->n_params) {
    SType outer = params[0];
    params.clear();
    for (u32 i = 0; i < outer.n_elems; i++) {
      SType e = outer.elems[i];
      // Promote Unit elements to i64 placeholders so the LLVM function
      // signature has no `void` parameters.
      if (e.k == SKind::Unit)
        e = st(SKind::FInt, 64);
      params.push_back(e);
    }
  }
  // Mangle the seed spec the same way call sites do, so the seed and
  // any later call-site lookup converge to a single full_key in `add`
  // and we don't end up emitting two definitions (a bare `foo` from the
  // seed plus a `foo$i64_...` from the call site) of the same function.
  std::string mangled = mangle(interner_.str(fd->name), params);
  std::string key = spec_key(fd->name.id, params);
  add(fd, std::move(params), ret, mangled, key);
}

void SpecializationCache::append_type_key(std::string &s,
                                          const SType &p) const {
  s += std::format("{}:{}", int(p.k), p.width);
  if (p.k == SKind::Tuple) {
    s += std::format(":{}[", p.struct_name_id);
    for (u32 i = 0; i < p.n_elems; i++) {
      if (i)
        s += ",";
      append_type_key(s, p.elems[i]);
    }
    s += "]";
  } else if (p.k == SKind::Vector || p.k == SKind::List) {
    s += "<";
    if (p.n_elems > 0 && p.elems)
      append_type_key(s, p.elems[0]);
    s += ">";
  } else if (p.k == SKind::LBits) {
    s += "LB";
  } else if (p.k == SKind::Union) {
    s += std::format("U{}", p.struct_name_id);
  }
}

std::string SpecializationCache::spec_key(u32 name_id,
                                          const std::vector<SType> &params,
                                          std::string_view suffix) const {
  std::string s = std::to_string(name_id);
  for (const SType &p : params) {
    s += "|";
    append_type_key(s, p);
  }
  if (!suffix.empty()) {
    s += "|";
    s += suffix;
  }
  return s;
}

void SpecializationCache::append_mangle(std::string &s, const SType &p) const {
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
  case SKind::LBits:
    s += "LB";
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
      // For small tuples include each element; for larger structs the
      // struct_name_id already disambiguates.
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
    if (p.elems)
      append_mangle(s, p.elems[0]);
    break;
  }
}

std::string
SpecializationCache::mangle(std::string_view base,
                            const std::vector<SType> &params) const {
  std::string s(base);
  if (params.empty())
    return s;
  s += "$";
  for (const SType &p : params) {
    append_mangle(s, p);
    s += "_";
  }
  // Loop ran at least once (params is non-empty), so the trailing
  // separator is always present.
  s.pop_back();
  return s;
}

bool SpecializationCache::find(const std::string &key, std::string *out_mangled,
                               SType *out_ret_ty) const {
  auto it = spec_cache_.find(key);
  if (it == spec_cache_.end())
    return false;
  *out_mangled = it->second;
  auto rit = spec_return_ty_.find(it->second);
  if (rit != spec_return_ty_.end())
    *out_ret_ty = rit->second;
  return true;
}

SType SpecializationCache::add(FunDef *fd, std::vector<SType> params, SType ret,
                               std::string mangled, const std::string &key,
                               std::vector<std::pair<u32, i64>> const_args,
                               std::vector<std::pair<u32, i64>> typevar_bindings) {
  // For may-throw functions the declared return type T is wrapped to
  // {T, exn_tag} so the optimizer sees the entire exception path in
  // pure SIR.  exn_tag: 0 = ok, >0 = threw (value is the variant tag
  // + 1 so that tag 0 is distinguishable from success).  The two-
  // element tuple fits in two registers on x86-64, avoiding a struct-
  // return ABI mismatch between LLVM first-class aggregates (returned
  // in RAX+RDX) and C structs > 16 bytes (returned via sret).
  if (may_throw_funcs_.contains(fd->name.id)) {
    SType value_ty = ret;
    if (value_ty.k == SKind::Unit)
      value_ty = st(SKind::FInt, 64);
    ret = out_module_->make_tuple_ty({value_ty, st(SKind::FInt, 64)}); // exn_tag
  }
  // The cache key has to include the mangled name when callers
  // pre-suffix it (e.g. with `$RN` for literal-arg-derived return widths)
  // — otherwise the first caller's spec wins and later callers reference
  // an undefined symbol at link time.
  std::string full_key = key + "|" + mangled;
  auto it = spec_cache_.find(full_key);
  if (it != spec_cache_.end())
    return spec_return_ty_[it->second];
  // Per-function specialisation cap: guards against runaway spec
  // creation when a const-argument parameter varies without bound
  // (e.g. a recursion counter decremented past its base case in a
  // branch the SIR builder can't const-fold). Real callsites never
  // need more than a handful of specs per function; past the cap we
  // refuse to build a new one and return the existing mangle, which
  // may read a stale return type but avoids the infinite-spec loop.
  constexpr u32 kSpecsPerFnCap = 256;
  u32 &count = specs_per_fn_[fd->name.id];
  if (count >= kSpecsPerFnCap) {
    // Reuse an existing spec's return type if we have one. This is
    // best-effort; the caller will emit a call to a mangled name
    // that may not be specialised under the cap, and the linker /
    // codegen will flag it if that's a real problem.
    return ret;
  }
  count++;
  spec_cache_[full_key] = mangled;
  spec_return_ty_[mangled] = ret;
  spec_worklist_.push_back({fd, std::move(params), ret, std::move(mangled),
                            std::move(const_args),
                            std::move(typevar_bindings)});
  return ret;
}

void SpecializationCache::drain(BodyBuilder build_one) {
  while (!spec_worklist_.empty()) {
    PendingSpec ps = std::move(spec_worklist_.back());
    spec_worklist_.pop_back();
    build_one(ps.fd, ps.params, ps.ret, ps.mangled, ps.const_args,
              ps.typevar_bindings);
  }
}

void SpecializationCache::set_return_ty(const std::string &mangled,
                                        SType ret_ty) {
  spec_return_ty_[mangled] = ret_ty;
}

} // namespace sail
