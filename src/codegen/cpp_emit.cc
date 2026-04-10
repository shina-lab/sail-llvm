#include "codegen/cpp_emit.h"

#include "codegen/mangle.h"

#include <algorithm>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sail {

namespace {

// OCaml Sail type abbreviation for one element: %bv<N> for bits,
// %i for int, %bool for bool, %unit for unit, etc. Used to build
// the OCaml-Sail-compatible tuple struct name.
std::string ocaml_ctyp_abbrev(const SType &t) {
  switch (t.k) {
  case SKind::FBits:
    return "%bv" + std::to_string(t.width == 0 ? 64 : t.width);
  case SKind::FInt:
    return "%i";
  case SKind::Bool:
    return "%bool";
  case SKind::Unit:
    return "%unit";
  case SKind::Str:
    return "%string";
  default:
    return "%unknown";
  }
}

// Build the OCaml Sail mangled name for an anonymous tuple:
// zencode("tuple_(" + "%bv64, %bv1" + ")"). This matches the
// naming convention OCaml Sail uses for tuple types in the C++
// header, so hand-written code that references
// `struct ztuple_z8z5bv64zCz0z5bv1z9` compiles.
std::string ocaml_tuple_name(const SType &t) {
  std::string raw = "tuple_(";
  for (u32 i = 0; i < t.n_elems; i++) {
    if (i)
      raw += ", ";
    raw += ocaml_ctyp_abbrev(t.elems[i]);
  }
  raw += ")";
  return zencode(raw);
}

// Build a stable string key for an anonymous tuple type (one with
// struct_name_id == 0) based on its element SIR types.
std::string anon_tuple_key(const SType &t) {
  if (t.k != SKind::Tuple || t.struct_name_id != 0 || t.n_elems == 0)
    return {};
  return ocaml_tuple_name(t);
}

// Anonymous tuple registry — maps tuple-key → C++ struct name.
// Populated by a first pass over all function signatures before
// the struct / ModelState / class sections are emitted.
struct AnonTupleRegistry {
  std::unordered_map<std::string, std::string> key_to_name;
  std::vector<std::pair<std::string, SType>> ordered; // (name, type)
  unsigned next_id = 0;

  // Register an anonymous tuple and return its C++ struct name.
  // Uses the OCaml Sail mangled name so hand-written code that
  // references `struct ztuple_z8z5bv64zCz0z5bv1z9` compiles.
  std::string ensure(const SType &t) {
    std::string k = anon_tuple_key(t);
    if (k.empty())
      return {};
    auto it = key_to_name.find(k);
    if (it != key_to_name.end())
      return it->second;
    // Use the OCaml Sail mangled name as the C++ struct name.
    std::string name = k; // key IS the ocaml_tuple_name
    key_to_name[k] = name;
    ordered.push_back({name, t});
    return name;
  }

  std::string lookup(const SType &t) const {
    std::string k = anon_tuple_key(t);
    auto it = key_to_name.find(k);
    return (it != key_to_name.end()) ? it->second : std::string{};
  }
};

// Map a SIR type to the C++ type used in the generated header.
//
// Supports the scalar shapes (Unit, Bool, Str, FInt, FBits ≤ 64,
// FBits > 64 via _BitInt) plus named Sail record types (struct
// definitions registered in `mod.struct_info`). The aggregate
// kinds Vector / Tuple-anon / Union / List that the wrapper
// pass doesn't yet declare lower to a sentinel "void *" — the
// caller skips the declaration with a TODO marker. Iters 5-7
// fill the remaining shapes in.
//
// Returns true if the type is fully supported (caller keeps the
// surrounding declaration); false otherwise.
//
// Takes the SModule by const-pointer so the named-struct lookup
// can resolve `SType::struct_name_id` against `mod.struct_info`.
// Pass nullptr for contexts that don't have a module handy
// (e.g. unit tests). `anon_tuples` is an optional registry for
// anonymous tuple types — when present, Tuple(struct_name_id==0)
// types are resolved through it.
bool cpp_type_for(const SType &t, const SModule *mod, const Interner *interner,
                  std::string *out,
                  const AnonTupleRegistry *anon_tuples = nullptr) {
  switch (t.k) {
  case SKind::Unit:
    *out = "unit";
    return true;
  case SKind::Bool:
    *out = "bool";
    return true;
  case SKind::Str:
    *out = "sail_string";
    return true;
  case SKind::FInt:
    // Sail's `int` lowers to a 64-bit native integer in our
    // GMP-free runtime. Narrower widths are stored at the same C++
    // width — code only ever observes the low N bits.
    *out = "int64_t";
    return true;
  case SKind::FBits:
    if (t.width == 0) {
      // Width-zero bits is a degenerate (Sail allows it for empty
      // bitvectors). Pick a 1-byte placeholder so the field still
      // has a type and the layout asserts confirm it.
      *out = "uint8_t";
      return true;
    }
    if (t.width <= 8)
      *out = "uint8_t";
    else if (t.width <= 16)
      *out = "uint16_t";
    else if (t.width <= 32)
      *out = "uint32_t";
    else if (t.width <= 64)
      *out = "uint64_t";
    else
      // Wider than a machine word. Use sail_bits_field<N> — a
      // wrapper around `_BitInt(N)` that has the same size and
      // alignment as the naked `_BitInt` but provides implicit
      // conversion to/from `lbits` so hand-written extern code
      // that passes register values to `bits_to_bytes` etc. works
      // without modification.
      *out = std::string("sail_bits_field<") + std::to_string(t.width) + ">";
    return true;
  case SKind::Tuple:
    // Named Sail record types carry their source name id on
    // SType::struct_name_id. When that's set and we have access
    // to the SModule's struct_info table, render the field's
    // type as the matching C++ struct name (z-encoded). Anonymous
    // tuples (struct_name_id == 0) are resolved through the
    // AnonTupleRegistry if one was provided. Remaining cases
    // fall through to the unsupported sentinel.
    if (t.struct_name_id != 0 && mod && interner) {
      auto it = mod->struct_info.find(t.struct_name_id);
      if (it != mod->struct_info.end()) {
        *out = zencode(interner->str(Symbol{t.struct_name_id}));
        return true;
      }
    }
    if (t.struct_name_id == 0 && t.n_elems > 0 && anon_tuples) {
      std::string name = anon_tuples->lookup(t);
      if (!name.empty()) {
        *out = name;
        return true;
      }
    }
    *out = "void *";
    return false;
  case SKind::Union:
    // Named tagged union resolves to the C++ struct emitted from
    // mod.union_info — the storage shape mirrors LLVM's
    // `{ i64 tag, [N x i8] payload }` byte-for-byte. Anonymous /
    // unregistered unions fall through to the sentinel.
    if (t.struct_name_id != 0 && mod && interner) {
      auto it = mod->union_info.find(t.struct_name_id);
      if (it != mod->union_info.end()) {
        *out = zencode(interner->str(Symbol{t.struct_name_id}));
        return true;
      }
    }
    *out = "void *";
    return false;
  case SKind::Vector:
  case SKind::List:
    *out = "void *";
    return false;
  }
  *out = "void *";
  return false;
}

// Field type used inside `ModelState`. Same scalar mapping as
// cpp_type_for, but registers must always have a concrete storage
// type. For shapes the simple mapper can't handle yet we fall back
// to int64_t so the field is at least size-correct for the common
// case; the LLVM struct that sailc emits is the source of truth for
// layout, and follow-up iterations replace this with explicit C++
// struct definitions for tuples/unions/etc.
std::string cpp_field_type_for(const SType &t, const SModule *mod,
                               const Interner *interner) {
  std::string s;
  if (cpp_type_for(t, mod, interner, &s))
    return s;
  return "int64_t";
}

// Register any anonymous tuple types reachable from `t` into the
// registry. A tuple is registerable when all its element types are
// renderable by cpp_type_for.
void register_anon_tuples(const SType &t, const SModule &mod,
                          const Interner &interner,
                          AnonTupleRegistry &registry) {
  if (t.k == SKind::Tuple && t.struct_name_id == 0 && t.n_elems > 0) {
    bool all_ok =
        std::all_of(t.elems, t.elems + t.n_elems, [&](const SType &e) {
          std::string tmp;
          return cpp_type_for(e, &mod, &interner, &tmp, &registry);
        });
    if (all_ok)
      registry.ensure(t);
  }
}

// Scan all function signatures in a module and register their
// anonymous tuple types.
void scan_anon_tuples(const SModule &mod, const Interner &interner,
                      AnonTupleRegistry &registry) {
  auto scan = [&](const SType &ret, const std::vector<SType> &params) {
    register_anon_tuples(ret, mod, interner, registry);
    for (const auto &p : params)
      register_anon_tuples(p, mod, interner, registry);
  };
  for (const auto &fn : mod.functions)
    scan(fn.return_ty, fn.param_tys);
  for (const auto &ue : mod.user_externs)
    scan(ue.ret, ue.params);
}

// Render a single ModelState field declaration as
// `<type_prefix> <name><array_suffix>`. Walks any number of
// nested SKind::Vector wrappers off the type, accumulating
// `[N]` suffixes — `vector(16, bits(64))` becomes
// `uint64_t name[16]`, `vector(6, vector(4, bits(8)))` becomes
// `uint8_t name[6][4]`. The innermost element type is mapped
// through cpp_field_type_for so scalar fallbacks still apply.
//
// LLVM lowers `vector(N, T)` as `[N x <T>]`, which on x86-64 has
// the same size and alignment as the corresponding C++ array.
// The Iter 1 layout asserts catch any drift if that ever stops
// being true (e.g. if a future LLVM picks a different vector ABI).
// Overload: when an LLVM-computed field size is known, use it as
// a byte-array fallback when the type mapper can't handle the
// innermost type. This prevents layout drift for anonymous tuples,
// unsupported union shapes, etc.
std::string render_field_decl(const SType &t, std::string_view name,
                              const SModule *mod, const Interner *interner,
                              u64 llvm_size = 0, u64 llvm_align = 0) {
  std::string suffix;
  const SType *cur = &t;
  while (cur->k == SKind::Vector) {
    suffix += "[";
    suffix += std::to_string(cur->width);
    suffix += "]";
    if (cur->n_elems == 0 || !cur->elems)
      break;
    cur = &cur->elems[0];
  }
  // OCaml Sail wraps vectors in a struct with a `.data` member:
  // `struct { T data[N]; }`. Hand-written extern code accesses
  // `m.zx87_ST.data[i]`. We match this convention when the
  // element type is a wide bits field (sail_bits_field), so the
  // `.data` member access compiles without modification. For
  // vectors of narrow types (uint64_t, int64_t, etc.) we use
  // plain arrays since OCaml Sail does the same.
  // OCaml Sail wraps ALL vectors in a struct with `.data[N]`.
  // Hand-written code accesses `m.zGPR.data[i]` for narrow vectors
  // too, not just wide-bits ones.
  bool wrap_in_data_struct = !suffix.empty();

  std::string type_prefix;
  std::string s;
  if (cpp_type_for(*cur, mod, interner, &s)) {
    type_prefix = s;
  } else if (llvm_size > 0 && suffix.empty()) {
    // The type mapper can't render this type (anonymous tuple,
    // unsupported union shape, etc.), but we know the LLVM alloc
    // size. Emit a raw byte array with matching alignment so the
    // ModelState field takes exactly the same storage the .o
    // expects. The layout asserts below catch any residual drift.
    if (llvm_align > 1)
      type_prefix =
          std::string("alignas(") + std::to_string(llvm_align) + ") uint8_t";
    else
      type_prefix = "uint8_t";
    suffix = "[" + std::to_string(llvm_size) + "]";
  } else {
    type_prefix = cpp_field_type_for(*cur, mod, interner);
  }
  // If the LLVM alignment exceeds C++'s natural alignment for this
  // type, prefix the field with `alignas(N)` so the C++ struct's
  // internal padding matches LLVM's byte-for-byte. This covers the
  // clang-vs-LLVM divergence for wide _BitInt types (clang gives
  // _BitInt(N>64) alignment 8, while LLVM gives iN alignment
  // next-power-of-2-bytes or similar) and for arrays whose element
  // type inherits the wider LLVM alignment.
  std::string align_prefix;
  if (llvm_align > 1) {
    align_prefix = std::string("alignas(") + std::to_string(llvm_align) + ") ";
  }
  std::string out;
  if (wrap_in_data_struct) {
    // Emit `struct { T data[N]; } name = {};` so hand-written
    // code that does `m.zx87_ST.data[i]` compiles. The struct
    // wrapper has the same size as the plain array.
    out = align_prefix + "struct { " + type_prefix + " data" + suffix + "; } " +
          std::string(name) + " = {}";
  } else {
    out = align_prefix + type_prefix;
    out += ' ';
    out += std::string(name);
    out += suffix;
    // Arrays can't be `= {}` zero-initialised at the field
    // declaration level in pre-C++20 syntax, but they can in C++20+
    // via `= {}`. Both produce a value-initialized aggregate.
    out += " = {}";
  }
  return out;
}

// OCaml Sail C++ convention helpers. These use the SailCppKind
// classification (derived from the original Sail type, NOT the
// monomorphized SIR type) to determine the C++ type and calling
// convention that the OCaml Sail backend would use.

bool ocaml_sail_needs_out_ptr(SModule::SailCppKind k) {
  return k == SModule::SailCppKind::SailInt ||
         k == SModule::SailCppKind::Lbits ||
         k == SModule::SailCppKind::Struct || k == SModule::SailCppKind::Union;
}

std::string ocaml_sail_cpp_type(SModule::SailCppKind k, u32 name_id = 0,
                                const Interner *interner = nullptr) {
  switch (k) {
  case SModule::SailCppKind::SailInt:
    return "sail_int";
  case SModule::SailCppKind::Lbits:
    return "lbits";
  case SModule::SailCppKind::Fbits:
    return "uint64_t";
  case SModule::SailCppKind::Bool:
    return "bool";
  case SModule::SailCppKind::Unit:
    return "unit";
  case SModule::SailCppKind::Str:
    return "sail_string";
  case SModule::SailCppKind::Enum:
    if (name_id && interner)
      return "enum " + zencode(interner->str(Symbol{name_id}));
    return "int64_t";
  default:
    return "int64_t";
  }
}

std::string ocaml_sail_out_ptr_type(SModule::SailCppKind k, u32 name_id = 0,
                                    const Interner *interner = nullptr) {
  if (k == SModule::SailCppKind::SailInt)
    return "sail_int";
  if (k == SModule::SailCppKind::Lbits)
    return "lbits";
  if ((k == SModule::SailCppKind::Union || k == SModule::SailCppKind::Struct) &&
      name_id && interner) {
    // Use the parameterized alias name (e.g. zoptionzIbzK) since
    // that's what hand-written extern code spells in method sigs.
    // Default to the "b" (bitvector) suffix — the most common
    // union parameterization in the Sail model corpus.
    return "struct " + zencode(interner->str(Symbol{name_id})) + "zIbzK";
  }
  return "int64_t";
}

// OCaml Sail externs that return unions (e.g. option<bits(64)>) write
// lbits-sized members into the out-pointer struct. Our sailc-generated
// union variants use fixed-width sail_bits_field<N> which is much smaller
// than lbits (8 bytes vs 136 bytes). The mismatch causes stack corruption.
// This struct provides a safe intermediate buffer that has the sailc
// kind field plus lbits-sized payload, enough for any OCaml extern to
// write into without overflow.
static constexpr size_t OCAML_UNION_BUF_SIZE = 256;
struct OcamlUnionBuf {
  int64_t kind;
  uint8_t payload[OCAML_UNION_BUF_SIZE];
};

// Build a parameter list for a function/method declaration. If
// `state_qual` is non-empty, prepend "<state_qual> *state" as the
// first parameter (used for extern "C" forward decls and reverse
// trampolines that need an explicit state pointer; class method
// declarations omit it because `this` covers it).
//
// Returns false if any param type is unsupported, in which case the
// caller should skip the declaration entirely.
bool render_param_list(const std::vector<SType> &param_tys,
                       std::string_view state_qual, std::string *out,
                       const SModule *mod = nullptr,
                       const Interner *interner = nullptr,
                       const AnonTupleRegistry *anon_tuples = nullptr) {
  std::string buf;
  if (!state_qual.empty()) {
    buf = std::string(state_qual);
    buf += " *state";
  }
  for (size_t i = 0; i < param_tys.size(); i++) {
    std::string pty;
    if (!cpp_type_for(param_tys[i], mod, interner, &pty, anon_tuples))
      return false;
    if (!buf.empty())
      buf += ", ";
    buf += pty;
    buf += " arg";
    buf += std::to_string(i);
  }
  *out = std::move(buf);
  return true;
}

// Build a comma-separated list of just the argument names (used to
// forward arguments from the C++ method body into the extern "C"
// callee). The first arg is "static_cast<ModelState *>(this)" if
// `pass_this` is true.
std::string render_arg_pass_list(size_t n_args, bool pass_this) {
  std::string buf;
  if (pass_this)
    buf = "static_cast<::sail_wrapper_state *>(this)";
  for (size_t i = 0; i < n_args; i++) {
    if (!buf.empty())
      buf += ", ";
    buf += "arg";
    buf += std::to_string(i);
  }
  return buf;
}

} // namespace

std::string emit_cpp_header(const SModule &mod, const Interner &interner,
                            const CppEmitOptions &opts) {
  std::ostringstream os;
  os << "// Generated by sailc --emit-cpp-wrapper. Do not edit.\n";
  os << "//\n";
  os << "// OCaml-Sail-compatible C++ wrapper around the sailc-built\n";
  os << "// .o sitting next to this header. Field and method names\n";
  os << "// use OCaml Sail's z-encoding (sail2/src/lib/util.ml zchar)\n";
  os << "// so user code that already targets the OCaml Sail C++\n";
  os << "// backend can include this header without changes.\n";
  os << "\n";
  os << "#ifndef SAIL_GENERATED_" << opts.class_name << "_H\n";
  os << "#define SAIL_GENERATED_" << opts.class_name << "_H\n";
  os << "\n";
  os << "#include <cstddef>\n";
  os << "#include <cstdint>\n";
  os << "#include \"sail.h\"\n";
  for (const auto &inc : opts.header_includes)
    os << "#include \"" << inc << "\"\n";
  os << "\n";
  os << "namespace " << opts.ns << " {\n";
  os << "\n";

  // ---- Anonymous tuple collection -----------------------------------
  //
  // Walk every function's param/return types and register any
  // anonymous tuples we encounter. The resulting struct
  // definitions are emitted ahead of the class so method
  // signatures can reference them by name.
  AnonTupleRegistry anon_tuples;
  scan_anon_tuples(mod, interner, anon_tuples);

  // (Anonymous tuple struct definitions are emitted after structs/
  // enums/unions below, because some tuples reference named struct
  // types that need to be declared first.)

  // Sail enum types — one C++ `enum` per entry in mod.enum_info.
  // Emitted with explicit tag values so the constants match what
  // sailc bakes into the .o's ConstInt instructions. OCaml Sail
  // emits the same names, so hand-written extern code that writes
  // `case Kind_zSomezIbzK:` keeps compiling.
  if (!mod.enum_info.empty()) {
    os << "// Sail enum types.\n";
    for (const auto &kv : mod.enum_info) {
      std::string enum_name = zencode(interner.str(Symbol{kv.first}));
      os << "enum " << enum_name << " {\n";
      for (const auto &v : kv.second) {
        os << "  " << zencode(interner.str(v.name)) << " = " << v.tag << ",\n";
      }
      os << "};\n";
    }
    os << "\n";
  }

  // Classify unions: those whose variant payloads reference struct
  // types must be emitted AFTER structs; others can go before (and
  // MUST go before, because struct fields may reference them by
  // value, e.g. `zoption zseg_override` inside zPrefixes).
  std::unordered_set<u32> unions_needing_structs;
  for (const auto &[uid, variants] : mod.union_info) {
    for (const auto &payload : variants) {
      for (const auto &pt : payload) {
        if (pt.k == SKind::Tuple && pt.struct_name_id != 0 &&
            mod.struct_info.contains(pt.struct_name_id))
          unions_needing_structs.insert(uid);
      }
    }
  }

  // Lambda to emit a single union definition (shared by both passes).
  auto emit_union_def = [&](u32 uid,
                            const std::vector<std::vector<SType>> &variants) {
    std::string union_name = zencode(interner.str(Symbol{uid}));
    auto nit = mod.union_variant_names.find(uid);
    bool has_variants = nit != mod.union_variant_names.end();
    // Kind enum
    if (has_variants) {
      os << "enum Kind_" << union_name << " {\n";
      for (size_t i = 0; i < nit->second.size(); i++)
        os << "  Kind_" << zencode(interner.str(nit->second[i])) << " = " << i
           << ",\n";
      os << "};\n";
    }
    u64 payload_sz = 8;
    auto pit = mod.union_payload_size.find(uid);
    if (pit != mod.union_payload_size.end())
      payload_sz = pit->second;
    if (payload_sz == 0)
      payload_sz = 1;
    os << "struct " << union_name << " {\n";
    os << "  int64_t kind;\n";
    os << "  union {\n";
    os << "    uint8_t __payload[" << payload_sz << "];\n";
    if (has_variants) {
      const auto &vnames = nit->second;
      for (size_t vi = 0, vcnt = std::min(vnames.size(), variants.size());
           vi < vcnt; vi++) {
        const auto &ptys = variants[vi];
        if (ptys.empty())
          continue;
        std::string vn = zencode(interner.str(vnames[vi]));
        if (ptys.size() == 1) {
          const SType &pt = ptys[0];
          std::string pty;
          u32 w = 64;
          if (pt.k == SKind::FBits && pt.width > 0)
            w = pt.width;
          if (pt.k == SKind::FBits || pt.k == SKind::FInt ||
              pt.k == SKind::Bool || pt.k == SKind::Unit)
            pty = "sail_bits_field<" + std::to_string(w) + ">";
          else {
            std::string tmp;
            if (cpp_type_for(pt, &mod, &interner, &tmp, nullptr))
              pty = tmp;
            else
              pty = "uint8_t __v" + std::to_string(vi) + "[" +
                    std::to_string(payload_sz) + "]";
          }
          os << "    " << pty << " " << vn << ";\n";
          for (const char *a : {"b", "i"})
            os << "    " << pty << " " << vn << "zI" << a << "zK;\n";
        } else {
          os << "    struct {\n";
          for (size_t ei = 0; ei < ptys.size(); ei++) {
            std::string ety;
            if (!cpp_type_for(ptys[ei], &mod, &interner, &ety, nullptr))
              ety = "int64_t";
            os << "      " << ety << " ztup" << ei << ";\n";
          }
          os << "    } " << vn << ";\n";
        }
      }
    }
    os << "  } variants;\n";
    os << "};\n";
  };

  // Phase 1: emit unions that DON'T reference struct types.
  if (!mod.union_info.empty()) {
    os << "// Sail tagged-union types (phase 1: no struct deps).\n";
    for (const auto &[uid, variants] : mod.union_info) {
      if (unions_needing_structs.contains(uid))
        continue;
      emit_union_def(uid, variants);
    }
    os << "\n";
  }

  // Sail record types — emitted before tagged unions because
  // union variant payloads reference struct types by value.
  if (!mod.struct_info.empty()) {
    os << "// Sail record types referenced from this model.\n";
    auto referenced_struct_ids =
        [&](const std::vector<SModule::StructFieldInfo> &fields,
            std::vector<u32> *out_ids) {
          for (const auto &f : fields) {
            const SType *cur = &f.type;
            while (cur->k == SKind::Vector && cur->n_elems && cur->elems)
              cur = &cur->elems[0];
            if (cur->k == SKind::Tuple && cur->struct_name_id != 0 &&
                mod.struct_info.contains(cur->struct_name_id))
              out_ids->push_back(cur->struct_name_id);
          }
        };
    std::unordered_map<u32, int> state;
    std::vector<u32> emit_order;
    std::function<void(u32)> visit = [&](u32 id) {
      auto it = state.find(id);
      if (it != state.end() && it->second == 2)
        return;
      if (it != state.end() && it->second == 1)
        return;
      state[id] = 1;
      auto fit = mod.struct_info.find(id);
      if (fit != mod.struct_info.end()) {
        std::vector<u32> deps;
        referenced_struct_ids(fit->second, &deps);
        for (u32 d : deps)
          visit(d);
      }
      state[id] = 2;
      emit_order.push_back(id);
    };
    for (const auto &kv : mod.struct_info)
      visit(kv.first);
    for (u32 id : emit_order) {
      auto it = mod.struct_info.find(id);
      if (it == mod.struct_info.end())
        continue;
      os << "struct " << zencode(interner.str(Symbol{id})) << " {\n";
      for (const auto &f : it->second)
        os << "  "
           << render_field_decl(f.type, zencode(interner.str(f.name)), &mod,
                                &interner)
           << ";\n";
      if (it->second.empty())
        os << "  char __sail_struct_padding = 0;\n";
      os << "};\n";
    }
    os << "\n";
  }

  // Phase 2: emit unions that DO reference struct types (now that
  // structs are fully defined above).
  if (!mod.union_info.empty()) {
    bool any = false;
    for (const auto &[uid, variants] : mod.union_info) {
      if (!unions_needing_structs.contains(uid))
        continue;
      if (!any) {
        os << "// Sail tagged-union types (phase 2: struct deps).\n";
        any = true;
      }
      emit_union_def(uid, variants);
    }
    if (any)
      os << "\n";
  }

  // OCaml Sail parameterized type name aliases. OCaml Sail mangles
  // `option<b>` as `zoptionzIbzK` (where zI = `<`, zK = `>`, and
  // `b` is the Sail type abbreviation for bitvector). Sailc only
  // emits the base union name (`zoption`). Hand-written extern code
  // that spells `struct zoptionzIbzK *rop` needs these aliases to
  // compile. We emit one per union × common type-parameter
  // abbreviation (b=bitvector, i=int) — enough for the sail-x86
  // corpus. A proper solution would replicate OCaml Sail's full
  // `string_of_ctyp` type encoding; that can come later as the
  // test corpus demands it.
  if (!mod.union_info.empty()) {
    os << "// OCaml Sail parameterized type name compatibility.\n";
    os << "// OCaml Sail mangles `option<b>` as `zoptionzIbzK`.\n";
    os << "// We emit empty derived structs so `struct zoptionzIbzK`\n";
    os << "// is a valid type with the same layout as our `zoption`.\n";
    for (const auto &[uid, _variants] : mod.union_info) {
      std::string base = zencode(interner.str(Symbol{uid}));
      for (const char *abbrev : {"b", "i"}) {
        os << "struct " << base << "zI" << abbrev << "zK : " << base
           << " {};\n";
      }
      auto nit = mod.union_variant_names.find(uid);
      if (nit != mod.union_variant_names.end()) {
        for (const char *abbrev : {"b", "i"}) {
          for (const auto &vname : nit->second) {
            std::string venc = zencode(interner.str(vname));
            os << "constexpr auto Kind_" << venc << "zI" << abbrev
               << "zK = Kind_" << venc << ";\n";
          }
        }
      }
    }
    os << "\n";
  }

  // Emit anonymous tuple struct definitions now that all named
  // struct / enum / union types they may reference are in scope.
  if (!anon_tuples.ordered.empty()) {
    os << "// Anonymous tuple types used in function signatures.\n";
    for (const auto &[name, ty] : anon_tuples.ordered) {
      os << "struct " << name << " {\n";
      for (u32 i = 0; i < ty.n_elems; i++) {
        std::string ety;
        cpp_type_for(ty.elems[i], &mod, &interner, &ety, &anon_tuples);
        os << "  " << ety << " ztup" << i << ";\n";
      }
      os << "};\n";
    }
    os << "\n";
  }

  // ModelState — one field per Sail register, in the same order
  // sailc lays out the LLVM struct, so the C++ type's field offsets
  // and sizes match the .o's getelementptr indices byte-for-byte.
  os << "// ModelState carries every Sail register as a plain data\n";
  os << "// field. Sailc owns this struct's layout and bakes the\n";
  os << "// offsets into the LLVM IR — the .o reads/writes registers\n";
  os << "// through constant getelementptr indices that point into a\n";
  os << "// `ModelState *` passed as every Sail function's first arg.\n";
  // LLVM's struct alignment may be higher than C++'s natural
  // alignment when wide _BitInt types are involved (clang gives
  // _BitInt(512) align 8 while LLVM gives i512 align 64). Stamp
  // an explicit alignas() from the LLVM-computed max field
  // alignment so the trailing padding (and therefore sizeof)
  // matches the .o's %ModelState byte-for-byte.
  u64 max_align = 0;
  for (u64 a : mod.state_layout.field_aligns)
    max_align = std::max(max_align, a);
  if (max_align > 8)
    os << "struct alignas(" << max_align << ") ModelState {\n";
  else
    os << "struct ModelState {\n";
  for (size_t ri = 0; ri < mod.registers.size(); ri++) {
    const auto &r = mod.registers[ri];
    u64 sz = (ri < mod.state_layout.field_sizes.size())
                 ? mod.state_layout.field_sizes[ri]
                 : 0;
    u64 al = (ri < mod.state_layout.field_aligns.size())
                 ? mod.state_layout.field_aligns[ri]
                 : 0;
    os << "  "
       << render_field_decl(r.ty, zencode(interner.str(r.name)), &mod,
                            &interner, sz, al)
       << ";\n";
  }
  if (mod.registers.empty()) {
    // Keep the struct non-empty so its size matches LLVM's 1-byte
    // fallback for empty structs (the runtime calls
    // __sail_state_size() which returns 1 in that case).
    os << "  char __sail_state_padding = 0;\n";
  }
  os << "};\n";
  os << "\n";

  // Layout safety net. Sailc owns ModelState's layout end-to-end:
  // it picks the field types in this header and bakes the matching
  // offsets into the LLVM IR getelementptr indices over in
  // codegen/lower.cc::build_state_type. The two surfaces have to
  // agree byte-for-byte or the .o will read/write off-field. We
  // stamp `static_assert(offsetof + sizeof)` lines below using the
  // LLVM-computed layout the lowering pass left on
  // module_.state_layout, so any drift between the two surfaces
  // surfaces a hard C++ compile error rather than silent runtime
  // memory corruption. Skipped only when state_layout is empty
  // (e.g. dump-only paths that don't run codegen).
  if (!mod.state_layout.field_offsets.empty() || mod.state_layout.size > 0) {
    os << "// Layout assertions vs. the .o's %ModelState. Drift\n";
    os << "// between this header and the codegen layer is a hard\n";
    os << "// compile error here.\n";
    os << "static_assert(sizeof(ModelState) == " << mod.state_layout.size
       << ", \"ModelState size mismatch with .o\");\n";
    for (size_t i = 0, n = std::min(mod.registers.size(),
                                    mod.state_layout.field_offsets.size());
         i < n; i++) {
      os << "static_assert(offsetof(ModelState, "
         << zencode(interner.str(mod.registers[i].name))
         << ") == " << mod.state_layout.field_offsets[i] << ", \"offset of "
         << zencode(interner.str(mod.registers[i].name)) << "\");\n";
    }
    os << "\n";
  }

  // Class declaration. ModelState is the FIRST base unconditionally
  // so its fields land at offset 0 of the class — that's what makes
  // `static_cast<ModelState *>(this)` zero-cost in the wrapper.
  std::string bases = "public ModelState";
  if (!opts.derive_from.empty())
    bases += ", " + opts.derive_from;

  os << "class " << opts.class_name << " : " << bases << " {\n";
  os << " public:\n";
  os << "  " << opts.class_name << "() = default;\n";
  os << "  ~" << opts.class_name << "() = default;\n";
  os << "  " << opts.class_name << "(const " << opts.class_name
     << " &) = delete;\n";
  os << "  " << opts.class_name << " &operator=(const " << opts.class_name
     << " &) = delete;\n";
  os << "\n";
  // OCaml Sail compatibility fields and lifecycle methods.
  os << "  struct zexception *current_exception = nullptr;\n";
  os << "  bool have_exception = false;\n";
  os << "  sail_string *throw_location = nullptr;\n";
  os << "\n";
  // OCaml Sail lifecycle stubs + register init alias.
  os << "  void model_init() { zsail_register_init(); }\n";
  os << "  void model_fini() {}\n";
  // OCaml Sail names the register-init function
  // `initialize_registers` which zencode-s to
  // `zinitializze_registers` (z→zz). sailc calls it
  // `sail_register_init` → `zsail_register_init`. Alias so
  // existing system simulator code compiles.
  os << "  void zinitializze_registers(unit = UNIT) { zsail_register_init(); "
        "}\n";
  os << "\n";

  // One method declaration per Sail function and per Sail extern.
  // Functions whose param/return types include shapes the Phase 3
  // type mapper can't render yet are skipped with a TODO marker so
  // the header still compiles end-to-end on the test corpus.
  auto emit_method_decl = [&](std::string_view name, u32 name_id,
                              const std::vector<SType> &params,
                              const SType &ret) {
    std::string ret_cpp;
    if (!cpp_type_for(ret, &mod, &interner, &ret_cpp, &anon_tuples)) {
      os << "  // TODO: unsupported return type for `" << name << "`\n";
      return;
    }
    // Check params with anon_tuples awareness.
    bool params_ok = true;
    for (const auto &p : params) {
      std::string tmp;
      if (!cpp_type_for(p, &mod, &interner, &tmp, &anon_tuples)) {
        params_ok = false;
        break;
      }
    }
    if (!params_ok) {
      os << "  // TODO: unsupported parameter type for `" << name << "`\n";
      return;
    }
    std::string param_list;
    render_param_list(params, /*state_qual=*/"", &param_list, &mod, &interner,
                      &anon_tuples);
    // Check if the val declaration has unit params that sailc
    // elided from the SIR. If so, append them as defaults so
    // both `m.zstep()` and `m.zstep(UNIT)` compile.
    auto vit = mod.val_cpp_sigs.find(name_id);
    if (vit != mod.val_cpp_sigs.end()) {
      size_t sir_params = params.size();
      const auto &val_kinds = vit->second.params;
      // Count unit params in the val that aren't in the SIR.
      size_t val_non_unit = 0;
      for (auto k : val_kinds)
        if (k != SModule::SailCppKind::Unit)
          val_non_unit++;
      if (val_non_unit == sir_params) {
        // The SIR has exactly the non-unit params. Append the
        // elided unit params as defaults.
        for (auto k : val_kinds) {
          if (k == SModule::SailCppKind::Unit) {
            if (!param_list.empty())
              param_list += ", ";
            param_list += "unit = UNIT";
          }
        }
      }
    }
    os << "  " << ret_cpp << " " << zencode(name) << "(" << param_list
       << ");\n";
  };

  // Sailc-implemented Sail functions become class methods.
  for (const auto &fn : mod.functions)
    emit_method_decl(interner.str(fn.name), fn.name.id, fn.param_tys,
                     fn.return_ty);

  // Base-name overloads for specialized methods. When sailc
  // monomorphizes a polymorphic function it emits a unique mangled
  // name like `ztranslate_addrz4B64_i64` (where `z4` is the zencode
  // of `$`, the specialization suffix delimiter). Hand-written
  // extern code on the class calls the BASE name
  // (`ztranslate_addr`), so we emit inline forwarding overloads
  // under the base name that dispatch to the specialized method.
  // C++ overload resolution picks the right specialization
  // automatically based on parameter types.
  {
    // For each method, extract the base name (before the first
    // `z4` zencode-of-$). Methods without `z4` already have
    // their base name and don't need an alias.
    const std::string spec_sep = "z4"; // zencode of '$'

    // First pass: collect (base_name, param_type_key) pairs and
    // detect collisions where two specializations share both the
    // base name AND parameter types (differing only in return type).
    // C++ can't overload on return type alone, so we skip aliases
    // for those groups.
    struct AliasEntry {
      std::string full_name, ret_cpp, param_decl, arg_pass;
    };
    // key = base_name + ":" + param_type_key
    std::unordered_map<std::string, std::vector<AliasEntry>> alias_groups;
    for (const auto &fn : mod.functions) {
      std::string full_name = zencode(interner.str(fn.name));
      auto pos = full_name.find(spec_sep);
      if (pos == std::string::npos)
        continue;
      std::string base = full_name.substr(0, pos);
      std::string ret_cpp;
      if (!cpp_type_for(fn.return_ty, &mod, &interner, &ret_cpp, &anon_tuples))
        continue;
      bool ok = true;
      std::string param_decl, arg_pass, param_key;
      for (size_t i = 0; i < fn.param_tys.size(); i++) {
        std::string pty;
        if (!cpp_type_for(fn.param_tys[i], &mod, &interner, &pty,
                          &anon_tuples)) {
          ok = false;
          break;
        }
        if (i) {
          param_decl += ", ";
          arg_pass += ", ";
          param_key += ",";
        }
        param_decl += pty + " a" + std::to_string(i);
        arg_pass += "a" + std::to_string(i);
        param_key += pty;
      }
      if (!ok)
        continue;
      std::string group_key = base + ":" + param_key;
      alias_groups[group_key].push_back(
          {full_name, ret_cpp, param_decl, arg_pass});
    }
    // Emit only aliases where each (base, param_types) pair
    // maps to exactly one specialization — C++ overload
    // resolution can pick it unambiguously.
    for (const auto &[key, entries] : alias_groups) {
      if (entries.size() != 1)
        continue; // return-type collision — skip
      const auto &e = entries[0];
      std::string base = key.substr(0, key.find(':'));
      // If the return type is an exception three-tuple
      // (__sail_tuple_N with 3 elements: {T, status, tag}),
      // unwrap it: call the specialized method, extract .e0
      // (the clean return value), and return that. This matches
      // OCaml Sail's convention where exception handling is
      // internal and the user-visible method returns T.
      // If the return type is an exception three-tuple (ztuple_...),
      // unwrap it: extract .ztup0 (the clean return value). This
      // matches OCaml Sail's convention where exception handling
      // is internal.
      if (e.ret_cpp.starts_with("ztuple_")) {
        os << "  auto " << base << "(" << e.param_decl << ") { return "
           << e.full_name << "(" << e.arg_pass << ").ztup0; }\n";
      } else {
        os << "  " << e.ret_cpp << " " << base << "(" << e.param_decl
           << ") { return " << e.full_name << "(" << e.arg_pass << "); }\n";
      }
    }
    os << "\n";
  }

  // User-provided externs (hand-written member methods like
  // sail-x86's `Model::z__read_mem`). These are declared with
  // OCaml Sail's C++ type conventions (sail_int for Sail int,
  // lbits for wide bits, out-pointer for int/wide-bits returns)
  // so the hand-written extern code can define them without
  // modification. Only populated when --emit-cpp-wrapper mode
  // is active.
  // Also declare methods for val declarations that have Sail-level
  // type sigs (in val_cpp_sigs) but weren't discovered by
  // lazy_declare_callee — these are hand-written methods called
  // by other hand-written methods, not by the .o. Without this,
  // functions like `z__f32_compare` (called from hand-written
  // x86-externals-common.cpp but never from Sail code) would be
  // missing from the class.
  std::unordered_set<u32> already_declared;
  for (const auto &fn : mod.functions)
    already_declared.insert(fn.name.id);
  // Also mark user_externs (declared from val_cpp_sigs) and
  // val declarations whose BASE name matches a Sail-defined
  // function (to prevent duplicates: the module_.functions loop
  // declares via the specialized name but val_cpp_sigs uses
  // the base name).
  for (const auto &[vid, sig] : mod.val_cpp_sigs) {
    // If any module_.function's unspecialized name matches this
    // val id, the function was already declared above.
    for (const auto &fn : mod.functions) {
      // Strip spec suffix (everything after '$') from the
      // interned name and check if it matches the val id.
      std::string_view fn_name = interner.str(fn.name);
      auto dollar = fn_name.find('$');
      std::string_view base = (dollar != std::string_view::npos)
                                  ? fn_name.substr(0, dollar)
                                  : fn_name;
      if (interner.str(Symbol{vid}) == base) {
        already_declared.insert(vid);
        break;
      }
    }
  }
  for (const auto &[name_id, sig] : mod.val_cpp_sigs) {
    if (already_declared.contains(name_id))
      continue;
    bool has_rop = ocaml_sail_needs_out_ptr(sig.ret);
    std::string ret_cpp;
    if (has_rop) {
      ret_cpp = "void";
    } else if (sig.ret == SModule::SailCppKind::Other &&
               sig.ret_sir_type.k == SKind::Tuple &&
               sig.ret_sir_type.struct_name_id == 0 &&
               sig.ret_sir_type.n_elems > 0) {
      // Anonymous tuple return — use the OCaml Sail tuple name.
      ret_cpp = "struct " + ocaml_tuple_name(sig.ret_sir_type);
    } else {
      ret_cpp = ocaml_sail_cpp_type(sig.ret, sig.ret_name_id, &interner);
    }
    os << "  " << ret_cpp << " " << zencode(interner.str(Symbol{name_id}))
       << "(";
    bool first = true;
    if (has_rop) {
      os << ocaml_sail_out_ptr_type(sig.ret, sig.ret_name_id, &interner)
         << " *rop";
      first = false;
    }
    for (size_t i = 0; i < sig.params.size(); i++) {
      if (!first)
        os << ", ";
      u32 pid = i < sig.param_name_ids.size() ? sig.param_name_ids[i] : 0;
      os << ocaml_sail_cpp_type(sig.params[i], pid, &interner) << " arg" << i;
      first = false;
    }
    os << ");\n";
  }

  // User extern method declarations are now all emitted by the
  // val_cpp_sigs loop above (which uses Sail-level types, so enum
  // returns and enum parameters resolve correctly). The
  // user_externs-driven reverse trampolines live in
  // emit_cpp_wrappers, not here.

  os << "};\n";
  os << "\n";
  os << "} // namespace " << opts.ns << "\n";
  os << "\n";
  os << "#endif\n";
  return os.str();
}

std::string emit_cpp_wrappers(const SModule &mod, const Interner &interner,
                              const CppEmitOptions &opts) {
  std::ostringstream os;
  os << "// Generated by sailc --emit-cpp-wrapper. Do not edit.\n";
  os << "//\n";
  os << "// Class-method definitions and extern trampolines that\n";
  os << "// bridge the C++ class API to the sailc-built .o. The .o\n";
  os << "// uses sailc's internal mangler (sailc_mangle) for symbol\n";
  os << "// names; the class methods use OCaml Sail's z-encoding for\n";
  os << "// user-visible names. We bind the two via asm() labels on\n";
  os << "// the extern \"C\" forward declarations.\n";
  os << "\n";
  std::string hdr = opts.header_filename.empty() ? opts.class_name + ".h"
                                                 : opts.header_filename;
  os << "#include \"" << hdr << "\"\n";
  os << "\n";
  // Pull the wrapper namespace's types into scope so the extern "C"
  // forward declarations below (which live outside any namespace) can
  // reference enums, structs, unions, and anonymous tuple types by
  // their unqualified names.
  os << "using namespace " << opts.ns << ";\n";
  os << "\n";
  // Padded buffer for OCaml Sail externs that return unions/structs
  // via out-pointer. OCaml externs write lbits-sized members into
  // the out-pointer, which is much larger than sailc's fixed-width
  // variants. This buffer prevents stack corruption.
  os << "struct OcamlUnionBuf { int64_t kind; uint8_t payload[256]; };\n\n";

  // Fully-qualified types used in extern "C" signatures. Class is
  // `<ns>::<ClassName>`; ModelState lives in the same namespace.
  // The `*_ptr` forms include the trailing `*` so we can drop them
  // straight into static_cast<>(this) and reinterpret_cast<>(state)
  // without composing the asterisk at every call site.
  std::string state_qual = "::" + opts.ns + "::ModelState";
  std::string state_ptr = state_qual + " *";
  std::string class_ptr = "::" + opts.ns + "::" + opts.class_name + " *";

  // ---- Forward declarations of the .o symbols ---------------------------
  //
  // Each Sail-defined function is exposed by the .o as
  //   <ret> sailc_mangle(name)(ModelState*, args...)
  // We declare it with the C++ identifier `__sail_<zencoded_name>`
  // so the body below can call it as a normal function, then attach
  // the asm() label to bind that C++ identifier to the actual
  // sailc-mangled symbol name (which can contain `$` and other
  // characters that aren't valid C++ identifiers).
  os << "extern \"C\" {\n";

  // Track which Sail functions/externs we successfully wrap so we
  // can emit matching method bodies in the next pass without
  // re-checking type support.
  struct WrapEntry {
    std::string raw_name;   // Sail-source name (interned)
    std::string symbol;     // sailc_mangle(raw_name)
    std::string forward_id; // __sail_<zencoded>
    std::string method_id;  // <zencoded>
    std::string ret_cpp;    // C++ return type text
    size_t arity = 0;
    bool is_extern = false;
    bool sret = false;      // uses output pointer for struct return
  };
  std::vector<WrapEntry> functions;
  std::vector<WrapEntry> externs;

  // Same anon_tuples registry as the header emitter — since both
  // files see the same SModule functions, the deterministic
  // sequential numbering will produce the same struct names.
  AnonTupleRegistry anon_tuples_w;
  scan_anon_tuples(mod, interner, anon_tuples_w);

  auto try_make_entry = [&](std::string_view name,
                            const std::vector<SType> &params, const SType &ret,
                            bool is_extern, WrapEntry *out_entry) -> bool {
    std::string ret_cpp;
    if (!cpp_type_for(ret, &mod, &interner, &ret_cpp, &anon_tuples_w))
      return false;
    for (const auto &p : params) {
      std::string ignored;
      if (!cpp_type_for(p, &mod, &interner, &ignored, &anon_tuples_w))
        return false;
    }
    out_entry->raw_name = std::string(name);
    out_entry->symbol = sailc_mangle(name);
    out_entry->forward_id = std::string("__sail_") + zencode(name);
    out_entry->method_id = zencode(name);
    out_entry->ret_cpp = std::move(ret_cpp);
    out_entry->arity = params.size();
    out_entry->is_extern = is_extern;
    out_entry->sret = (ret.k == SKind::Tuple && ret.n_elems > 2);
    return true;
  };

  auto emit_extern_forward = [&](const WrapEntry &e,
                                 const std::vector<SType> &params) {
    std::string param_list;
    render_param_list(params, state_qual, &param_list, &mod, &interner,
                      &anon_tuples_w);
    if (e.sret) {
      // sret: void fn(ret_type *out, state, params...) asm("symbol");
      std::string sret_param = e.ret_cpp + " *__sret";
      if (!param_list.empty())
        sret_param += ", ";
      os << "  void " << e.forward_id << "(" << sret_param << param_list
         << ") asm(\"" << e.symbol << "\");\n";
    } else {
      os << "  " << e.ret_cpp << " " << e.forward_id << "(" << param_list
         << ") asm(\"" << e.symbol << "\");\n";
    }
  };

  for (const auto &fn : mod.functions) {
    WrapEntry e;
    if (!try_make_entry(interner.str(fn.name), fn.param_tys, fn.return_ty,
                        /*is_extern=*/false, &e))
      continue;
    emit_extern_forward(e, fn.param_tys);
    functions.push_back(std::move(e));
  }
  // module_.externs are stateless C runtime helpers
  // (sail_print_endline, pow2, ...), not user-defined member
  // methods, so they have no class API surface and no reverse
  // trampoline. Phase 3.x will introduce a separate user-extern
  // table populated by sir_build for hand-written extern member
  // methods (the path that sail-x86's z__read_mem etc. take).
  os << "}\n";
  os << "\n";

  // ---- Class method bodies ---------------------------------------------
  //
  // For each sailc-implemented Sail function, define the
  // corresponding `Class::z<name>(args...)` method as a one-line
  // forward into `__sail_z<name>` (the asm-labelled extern "C"
  // declared above), passing `static_cast<ModelState *>(this)` as
  // the state pointer. Externs are user-defined member methods —
  // we don't emit bodies for them.
  os << "namespace " << opts.ns << " {\n\n";
  for (const auto &e : functions) {
    // Build the C++ method signature again here so the definition
    // matches the header declaration exactly. We re-walk param types
    // because we don't carry them on WrapEntry — they live on the
    // SModule. Look them up by name.
    const SFunction *fn = nullptr;
    for (const auto &candidate : mod.functions) {
      if (interner.str(candidate.name) == e.raw_name) {
        fn = &candidate;
        break;
      }
    }
    if (!fn)
      continue;
    std::string param_list;
    render_param_list(fn->param_tys, /*state_qual=*/"", &param_list, &mod,
                      &interner, &anon_tuples_w);
    // Match the header's unit default param: if val_cpp_sigs says
    // the function has unit params that the SIR elided, add them
    // to the definition too (without defaults — definitions can't
    // repeat defaults).
    auto vit = mod.val_cpp_sigs.find(fn->name.id);
    if (vit == mod.val_cpp_sigs.end()) {
      // Try base name (before $ specialization suffix).
      std::string_view fn_name = interner.str(fn->name);
      auto dollar = fn_name.find('$');
      if (dollar != std::string_view::npos) {
        // Linear search for matching base-name val
        for (const auto &[vid, vsig] : mod.val_cpp_sigs) {
          if (interner.str(Symbol{vid}) == fn_name.substr(0, dollar)) {
            vit = mod.val_cpp_sigs.find(vid);
            break;
          }
        }
      }
    }
    if (vit != mod.val_cpp_sigs.end()) {
      for (auto k : vit->second.params) {
        if (k == SModule::SailCppKind::Unit) {
          if (!param_list.empty())
            param_list += ", ";
          param_list += "unit";
        }
      }
    }

    os << e.ret_cpp << " " << opts.class_name << "::" << e.method_id << "("
       << param_list << ") {\n";
    // Forward into the .o symbol. Pass
    // `static_cast<ModelState *>(this)` (zero-cost because
    // ModelState is the first base) followed by each named arg.
    // OCaml Sail's `unit` is a typedef for int with value 0, so we
    // always `return` from the forward — the void case doesn't
    // arise (Sail unit returns flow through the typedef).
    std::string call_args;
    if (e.sret)
      call_args = "&__result, ";
    call_args += "static_cast<" + state_ptr + ">(this)";
    for (size_t i = 0; i < e.arity; i++) {
      call_args += ", arg";
      call_args += std::to_string(i);
    }
    if (e.sret) {
      os << "  " << e.ret_cpp << " __result = {};\n";
      os << "  " << e.forward_id << "(" << call_args << ");\n";
      os << "  return __result;\n";
    } else {
      os << "  return " << e.forward_id << "(" << call_args << ");\n";
    }
    os << "}\n";
    os << "\n";
  }
  os << "} // namespace " << opts.ns << "\n";
  os << "\n";

  // ---- Reverse trampolines for user-provided externs ----------------
  //
  // When --emit-cpp-wrapper is active, the .o calls user externs
  // with a state pointer prepended: `<ret> <sym>(state, args...)`.
  // The user defines them as member methods on the C++ class:
  // `<ret> Class::z<name>(args...)`. We bridge the two here:
  // emit `extern "C" <ret> <forward>(state*, args...) { return
  // reinterpret_cast<Class*>(state)->z<name>(args...); }` for
  // each entry in mod.user_externs. The asm-label on the forward
  // binds it to the sailc-mangled symbol name.
  // ---- Reverse trampolines with type conversion ---------------------
  //
  // The .o calls user externs with sailc's native types. The user
  // defines them as member methods with OCaml Sail's C++ types. The
  // trampoline bridges:
  //   - FInt(64) params: .o passes int64_t → trampoline passes &arg
  //     (address of stack int64_t = valid sail_int)
  //   - FBits(>64) params: .o passes _BitInt(N) → trampoline wraps
  //     in lbits{ .len=N, .bits={...} }
  //   - FInt/FBits(>64) returns: method writes to out-pointer →
  //     trampoline extracts value and returns native type
  //   - Everything else: passes through unchanged
  if (!mod.user_externs.empty()) {
    os << "// Reverse trampolines: .o native types ↔ OCaml Sail C++ types.\n";
    os << "extern \"C\" {\n";
    for (const auto &ue : mod.user_externs) {
      // Build the .o-side (native) signature.
      std::string native_ret;
      if (!cpp_type_for(ue.ret, &mod, &interner, &native_ret, &anon_tuples_w))
        continue;
      std::string native_params;
      if (!render_param_list(ue.params, state_qual, &native_params, &mod,
                             &interner, &anon_tuples_w))
        continue;

      // Look up the Sail-level type classification.
      auto sig_it = mod.val_cpp_sigs.find(ue.name_id);

      auto ret_kind = SModule::SailCppKind::Other;
      u32 ret_name_id2 = 0;
      std::vector<SModule::SailCppKind> param_kinds;
      if (sig_it != mod.val_cpp_sigs.end()) {
        ret_kind = sig_it->second.ret;
        ret_name_id2 = sig_it->second.ret_name_id;
        param_kinds = sig_it->second.params;
      } else {
        ret_kind = (ue.ret.k == SKind::FInt) ? SModule::SailCppKind::SailInt
                   : (ue.ret.k == SKind::FBits && ue.ret.width > 64)
                       ? SModule::SailCppKind::Lbits
                       : SModule::SailCppKind::Fbits;
        for (const auto &p : ue.params)
          param_kinds.push_back((p.k == SKind::FInt)
                                    ? SModule::SailCppKind::SailInt
                                : (p.k == SKind::FBits && p.width > 64)
                                    ? SModule::SailCppKind::Lbits
                                    : SModule::SailCppKind::Fbits);
      }

      std::string fwd = std::string("__sail_ue_") + zencode(ue.raw_name);
      std::string method = zencode(ue.raw_name);
      bool has_rop = ocaml_sail_needs_out_ptr(ret_kind);

      // Externs with polymorphic bitvector returns (lbits_ret) use
      // a regular out-pointer: void fn(ret_type *out, state, ...).
      // No sret attribute — just a plain pointer parameter.
      if (ue.lbits_ret) {
        std::string out_param = native_ret + " *__out";
        if (!native_params.empty())
          out_param += ", ";
        os << "void " << fwd << "(" << out_param << native_params
           << ") asm(\"" << ue.symbol << "\");\n";
        os << "void " << fwd << "(" << out_param << native_params
           << ") {\n";
      } else {
        os << native_ret << " " << fwd << "(" << native_params << ") asm(\""
           << ue.symbol << "\");\n";
        os << native_ret << " " << fwd << "(" << native_params << ") {\n";
      }
      os << "  auto *self = reinterpret_cast<" << class_ptr << ">(state);\n";

      // Build method_args by walking val_cpp_sigs params and mapping
      // each to the corresponding SIR arg from the .o. sailc may
      // elide `unit` params (they carry no info), so val_cpp_sigs
      // can have MORE params than the .o provides. Enum params need
      // a cast from int64_t.
      std::string method_args;
      if (has_rop) {
        std::string rop_type =
            ocaml_sail_out_ptr_type(ret_kind, ret_name_id2, &interner);
        if (ret_kind == SModule::SailCppKind::Union ||
            ret_kind == SModule::SailCppKind::Struct) {
          // OCaml Sail externs write lbits-sized members into the
          // out-pointer, but sailc's union variants use fixed-width
          // fields (sail_bits_field<N>). Use a padded buffer to avoid
          // stack corruption, then cast for the method call.
          os << "  OcamlUnionBuf __rop_buf = {};\n";
          os << "  auto *__rop = reinterpret_cast<" << rop_type
             << " *>(&__rop_buf);\n";
          method_args = "__rop";
        } else {
          os << "  " << rop_type << " __rop = {};\n";
          method_args = "&__rop";
        }
      }
      std::vector<u32> sail_param_name_ids;
      if (sig_it != mod.val_cpp_sigs.end())
        sail_param_name_ids = sig_it->second.param_name_ids;
      size_t sir_idx = 0; // index into the .o's SIR params
      for (size_t si = 0; si < param_kinds.size(); si++) {
        if (!method_args.empty())
          method_args += ", ";
        auto pk = param_kinds[si];
        u32 pk_name =
            si < sail_param_name_ids.size() ? sail_param_name_ids[si] : 0;
        if (pk == SModule::SailCppKind::Unit) {
          // Unit params are elided from the .o's signature —
          // synthesize UNIT.
          method_args += "UNIT";
        } else if (pk == SModule::SailCppKind::SailInt &&
                   sir_idx < ue.params.size()) {
          method_args += "&arg" + std::to_string(sir_idx++);
        } else if (pk == SModule::SailCppKind::Lbits &&
                   sir_idx < ue.params.size()) {
          std::string tmp = "__lb" + std::to_string(sir_idx);
          u32 w = ue.params[sir_idx].width;
          // The lbits.len must reflect the actual bit width, not a
          // default. For externs like __write_mem(addr, n, data) where
          // n is the bit count of data, use n as the runtime len.
          // Search backwards for a preceding FInt/.SailInt param to
          // use as the runtime bit count.
          std::string len_expr;
          // Always check for a preceding int param that carries the
          // bit count, even when w is fixed — the SIR may have
          // defaulted a polymorphic width to 64.
          for (size_t k = sir_idx; k > 0; k--) {
            if (ue.params[k - 1].k == SKind::FInt) {
              len_expr = "(uint64_t)arg" + std::to_string(k - 1);
              break;
            }
          }
          if (len_expr.empty())
            len_expr = std::to_string(w ? w : 64);
          os << "  lbits " << tmp << " = {}; " << tmp << ".len = "
             << len_expr << "; memcpy(" << tmp << ".bits, &arg"
             << sir_idx << ", sizeof(arg" << sir_idx << "));\n";
          method_args += tmp;
          sir_idx++;
        } else if (pk == SModule::SailCppKind::Enum &&
                   sir_idx < ue.params.size()) {
          std::string enum_name =
              pk_name ? ("enum " + zencode(interner.str(Symbol{pk_name})))
                      : "int64_t";
          method_args += "static_cast<" + enum_name + ">(arg" +
                         std::to_string(sir_idx++) + ")";
        } else if (sir_idx < ue.params.size()) {
          method_args += "arg" + std::to_string(sir_idx++);
        } else {
          method_args += "UNIT"; // fallback for unmatched
        }
      }
      // Pass any remaining SIR args not covered by val_cpp_sigs.
      for (; sir_idx < ue.params.size(); sir_idx++) {
        if (!method_args.empty())
          method_args += ", ";
        method_args += "arg" + std::to_string(sir_idx);
      }

      os << "  ";
      if (!has_rop && native_ret != "void" && native_ret != "unit")
        os << "return ";
      os << "self->" << method << "(" << method_args << ");\n";

      if (has_rop) {
        if (ret_kind == SModule::SailCppKind::SailInt) {
          os << "  return __rop[0];\n";
        } else if (ret_kind == SModule::SailCppKind::Lbits) {
          // For wide returns (> 64 bit), memcpy from the lbits buffer
          if (ue.lbits_ret) {
            // Write result through the regular output pointer.
            os << "  memcpy(__out, __rop.bits, sizeof(*__out));\n";
          } else {
            os << "  " << native_ret << " __ret = {};\n";
            os << "  memcpy(&__ret, __rop.bits, sizeof(__ret));\n";
            os << "  return __ret;\n";
          }
        } else {
          // Struct/Union: the OCaml extern writes the variant payload
          // starting right after the kind field. Our sail.h provides
          // template overloads of CREATE_OF(lbits,fbits) for
          // sail_bits_field<N>* that write the value directly into
          // the field (no lbits wrapper). Copy the payload from byte
          // sizeof(kind) in the buffer to __ret.variants.
          os << "  " << native_ret << " __ret = {};\n";
          os << "  __ret.kind = __rop_buf.kind;\n";
          os << "  memcpy(&__ret.variants, "
                "((char*)&__rop_buf) + sizeof(int64_t), "
                "sizeof(__ret.variants));\n";
          os << "  return __ret;\n";
        }
      } else if (native_ret == "unit") {
        os << "  return UNIT;\n";
      }
      os << "}\n\n";
    }
    os << "} // extern \"C\"\n\n";
  }

  return os.str();
}

} // namespace sail
