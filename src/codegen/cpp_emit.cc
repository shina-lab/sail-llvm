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
  case SKind::LBits:
    return "%bv";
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
// definitions registered in `cpp_abi.struct_info`). The aggregate
// kinds Vector / Tuple-anon / Union / List that the wrapper
// pass doesn't yet declare lower to a sentinel "void *" — the
// caller skips the declaration with a TODO marker. Iters 5-7
// fill the remaining shapes in.
//
// Returns true if the type is fully supported (caller keeps the
// surrounding declaration); false otherwise.
//
// Takes the SModule by const-pointer so the named-struct lookup
// can resolve `SType::struct_name_id` against `cpp_abi.struct_info`.
// Pass nullptr for contexts that don't have a module handy
// (e.g. unit tests). `anon_tuples` is an optional registry for
// anonymous tuple types — when present, Tuple(struct_name_id==0)
// types are resolved through it.
bool cpp_type_for(const SType &t, const SModule *mod,
                  const CppAbiMetadata *cpp_abi,
                  const Interner *interner, std::string *out,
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
    if (t.width <= 64)
      *out = "int64_t";
    else
      *out = "__int128";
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
  case SKind::LBits:
    *out = "lbits";
    return true;
  case SKind::Tuple:
    // Named Sail record types carry their source name id on
    // SType::struct_name_id. When that's set and we have access
    // to the wrapper metadata's struct_info table, render the field's
    // type as the matching C++ struct name (z-encoded). Anonymous
    // tuples (struct_name_id == 0) are resolved through the
    // AnonTupleRegistry if one was provided. Remaining cases
    // fall through to the unsupported sentinel.
    if (t.struct_name_id != 0 && cpp_abi && interner) {
      auto it = cpp_abi->struct_info.find(t.struct_name_id);
      if (it != cpp_abi->struct_info.end()) {
        *out = zencode(interner->str(Symbol{t.struct_name_id}));
        if (cpp_abi->wide_extern_records.contains(t.struct_name_id))
          *out += "::storage";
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
    // cpp_abi.union_info — the storage shape mirrors LLVM's
    // `{ i64 tag, [N x i8] payload }` byte-for-byte. Anonymous /
    // unregistered unions fall through to the sentinel.
    if (t.struct_name_id != 0 && cpp_abi && interner) {
      auto it = cpp_abi->union_info.find(t.struct_name_id);
      if (it != cpp_abi->union_info.end()) {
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
                               const CppAbiMetadata *cpp_abi,
                               const Interner *interner) {
  std::string s;
  if (cpp_type_for(t, mod, cpp_abi, interner, &s))
    return s;
  return "int64_t";
}

// Register any anonymous tuple types reachable from `t` into the
// registry. A tuple is registerable when all its element types are
// renderable by cpp_type_for.
void register_anon_tuples(const SType &t, const SModule &mod,
                          const CppAbiMetadata &cpp_abi,
                          const Interner &interner,
                          AnonTupleRegistry &registry) {
  if (t.k == SKind::Tuple && t.struct_name_id == 0 && t.n_elems > 0) {
    bool all_ok =
        std::all_of(t.elems, t.elems + t.n_elems, [&](const SType &e) {
          std::string tmp;
          return cpp_type_for(e, &mod, &cpp_abi, &interner, &tmp, &registry);
        });
    if (all_ok)
      registry.ensure(t);
  }
}

// Scan all function signatures in a module and register their
// anonymous tuple types.
void scan_anon_tuples(const SModule &mod, const CppAbiMetadata &cpp_abi,
                      const Interner &interner, AnonTupleRegistry &registry) {
  auto scan = [&](const SType &ret, const std::vector<SType> &params) {
    register_anon_tuples(ret, mod, cpp_abi, interner, registry);
    for (const auto &p : params)
      register_anon_tuples(p, mod, cpp_abi, interner, registry);
  };
  for (const auto &fn : mod.functions)
    scan(fn.return_ty, fn.param_tys);
  for (const auto &[_, ext] : cpp_abi.externs) {
    scan(ext.sail_sig.ret_sir_type, ext.sail_sig.param_sir_types);
    if (ext.has_native_symbol())
      scan(ext.native_ret, ext.native_params);
  }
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
                              const SModule *mod,
                              const CppAbiMetadata *cpp_abi,
                              const Interner *interner, u64 llvm_size = 0,
                              u64 llvm_align = 0) {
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
  if (cur->k == SKind::FInt && cur->struct_name_id && cpp_abi &&
      cpp_abi->enum_info.contains(cur->struct_name_id)) {
    type_prefix = "enum " + zencode(interner->str(Symbol{cur->struct_name_id}));
  } else if (cpp_type_for(*cur, mod, cpp_abi, interner, &s)) {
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
    type_prefix = cpp_field_type_for(*cur, mod, cpp_abi, interner);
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

std::string ocaml_sail_cpp_type(CppAbiMetadata::SailCppKind k,
                                u32 name_id = 0,
                                const Interner *interner = nullptr) {
  switch (k) {
  case CppAbiMetadata::SailCppKind::MachInt:
    return "int64_t";
  case CppAbiMetadata::SailCppKind::SailInt:
    return "sail_int";
  case CppAbiMetadata::SailCppKind::Lbits:
    return "lbits";
  case CppAbiMetadata::SailCppKind::Fbits:
    return "uint64_t";
  case CppAbiMetadata::SailCppKind::Bool:
    return "bool";
  case CppAbiMetadata::SailCppKind::Unit:
    return "unit";
  case CppAbiMetadata::SailCppKind::Str:
    return "sail_string";
  case CppAbiMetadata::SailCppKind::Struct:
    return "struct " + zencode(interner->str(Symbol{name_id}));
  case CppAbiMetadata::SailCppKind::Enum:
    if (name_id && interner)
      return "enum " + zencode(interner->str(Symbol{name_id}));
    return "int64_t";
  default:
    return "int64_t";
  }
}

std::string ocaml_sail_out_ptr_type(CppAbiMetadata::SailCppKind k,
                                    u32 name_id = 0,
                                    const Interner *interner = nullptr) {
  if (k == CppAbiMetadata::SailCppKind::SailInt)
    return "sail_int";
  if (k == CppAbiMetadata::SailCppKind::Lbits)
    return "lbits";
  if (k == CppAbiMetadata::SailCppKind::Struct)
    return ocaml_sail_cpp_type(k, name_id, interner);
  if (k == CppAbiMetadata::SailCppKind::Union && name_id && interner) {
    // Use the parameterized alias name (e.g. zoptionzIbzK) since
    // that's what hand-written extern code spells in method sigs.
    // Default to the "b" (bitvector) suffix — the most common
    // union parameterization in the Sail model corpus.
    return "struct " + zencode(interner->str(Symbol{name_id})) + "zIbzK";
  }
  return "int64_t";
}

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
                       const CppAbiMetadata *cpp_abi = nullptr,
                       const Interner *interner = nullptr,
                       const AnonTupleRegistry *anon_tuples = nullptr,
                       bool bridge = false) {
  std::string buf;
  if (!state_qual.empty()) {
    buf = std::string(state_qual);
    buf += " *state";
  }
  for (size_t i = 0; i < param_tys.size(); i++) {
    std::string pty;
    if (!cpp_type_for(param_tys[i], mod, cpp_abi, interner, &pty,
                      anon_tuples))
      return false;
    if (!buf.empty())
      buf += ", ";
    if (bridge && CppAbiMetadata::indirect_bits(param_tys[i]))
      buf += "const " + pty + " *arg";
    else
      buf += pty + " arg";
    buf += std::to_string(i);
  }
  *out = std::move(buf);
  return true;
}


} // namespace

std::string emit_cpp_header(const SModule &mod, const Interner &interner,
                            const CppAbiMetadata &cpp_abi,
                            const CppEmitOptions &opts) {
  std::ostringstream os;
  bool has_exception_union = false;
  for (const auto &[uid, _variants] : cpp_abi.union_variant_names) {
    if (interner.str(Symbol{uid}) == "exception") {
      has_exception_union = true;
      break;
    }
  }
  std::unordered_set<std::string> may_throw_names;
  for (u32 id : cpp_abi.may_throw_funcs)
    may_throw_names.insert(std::string(interner.str(Symbol{id})));
  std::unordered_set<std::string> exported_names;
  for (u32 id : cpp_abi.exported_funcs)
    exported_names.insert(std::string(interner.str(Symbol{id})));
  auto is_exported_fn = [&](std::string_view raw_name) {
    if (raw_name == "main" || raw_name == "sail_register_init")
      return true;
    auto dollar = raw_name.find('$');
    std::string_view base =
        (dollar == std::string_view::npos) ? raw_name : raw_name.substr(0, dollar);
    return exported_names.contains(std::string(base));
  };
  os << "// Generated by sailc --cpp. Do not edit.\n";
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
  os << "#include <array>\n";
  os << "#include <cstddef>\n";
  os << "#include <cstring>\n";
  os << "#include <cstdint>\n";
  os << "#include \"sail.h\"\n";
  for (const auto &inc : opts.header_includes)
    os << "#include \"" << inc << "\"\n";
  os << "\n";
  os << "#ifndef SAIL_BITS_FIELD_DEFINED\n";
  os << "#define SAIL_BITS_FIELD_DEFINED 1\n";
  // LLVM aligns _BitInt / iN with N > 64 to 16 bytes on x86-64 and
  // rounds the alloc size up to the alignment boundary. A plain
  // `uint64_t __value[ceil(N/64)]` has natural alignment 8 and size
  // ceil(N/64)*8 bytes, which differs from LLVM's alloc size
  // whenever ceil(N/64)*8 is not a multiple of 16 (e.g. bits(192) →
  // C++ 24 vs LLVM 32). That divergence shows up as a ModelState
  // offset drift in the header's static_assert. Give the template
  // the 16-byte alignment upstream LLVM uses for N > 64 so sizeof
  // lines up with getTypeAllocSize.
  os << "template <int N>\n";
  os << "struct alignas((N) > 64 ? 16 : alignof(uint64_t)) sail_bits_field {\n";
  os << "  uint64_t __value[(N + 63) / 64] = {};\n";
  os << "  static constexpr uint64_t len = N;\n";
  os << "  sail_bits_field() = default;\n";
  os << "  sail_bits_field(const lbits &src) { *this = src; }\n";
  os << "  operator lbits() const {\n";
  os << "    lbits r = {};\n";
  os << "    r.len = N;\n";
  os << "    static_assert(sizeof(__value) <= sizeof(r.bits));\n";
  os << "    std::memcpy(r.bits, &__value, sizeof(__value));\n";
  os << "    return r;\n";
  os << "  }\n";
  os << "  sail_bits_field &operator=(const lbits &lb) {\n";
  os << "    static_assert(sizeof(__value) <= sizeof(lb.bits));\n";
  os << "    std::memset(__value, 0, sizeof(__value));\n";
  os << "    std::memcpy(&__value, lb.bits, sizeof(__value));\n";
  os << "    return *this;\n";
  os << "  }\n";
  os << "};\n";
  os << "template <int N>\n";
  os << "static inline void bits_to_bytes(sail_bits_field<N> val, uint8_t *out,\n";
  os << "                                 size_t nbytes) {\n";
  os << "  std::memcpy(out, &val.__value, nbytes);\n";
  os << "}\n";
  os << "template <int N>\n";
  os << "static inline void bytes_to_bits(sail_bits_field<N> *out, const uint8_t *in,\n";
  os << "                                 size_t nbytes, size_t nbits) {\n";
  os << "  (void)nbytes;\n";
  os << "  (void)nbits;\n";
  os << "  std::memset(out->__value, 0, sizeof(out->__value));\n";
  os << "  std::memcpy(&out->__value, in, (nbits + 7) / 8);\n";
  os << "}\n";
  os << "template <int N> static inline void create_lbits(sail_bits_field<N> *p) {\n";
  os << "  std::memset(p->__value, 0, sizeof(p->__value));\n";
  os << "}\n";
  os << "template <int N> static inline void kill_lbits(sail_bits_field<N> *) {}\n";
  os << "template <int N> static inline void recreate_lbits(sail_bits_field<N> *p) {\n";
  os << "  std::memset(p->__value, 0, sizeof(p->__value));\n";
  os << "}\n";
  os << "template <int N>\n";
  os << "static inline void copy_lbits(sail_bits_field<N> *dst, const lbits &src) {\n";
  os << "  *dst = src;\n";
  os << "}\n";
  os << "template <int N>\n";
  os << "static inline void store_fbits_into(sail_bits_field<N> *out, fbits v) {\n";
  os << "  std::memset(out->__value, 0, sizeof(out->__value));\n";
  os << "  std::memcpy(out->__value, &v, sizeof(v));\n";
  os << "}\n";
  os << "template <int N>\n";
  os << "static inline void convert_lbits_of_fbits(sail_bits_field<N> *out, fbits v,\n";
  os << "                                          uint64_t, bool) {\n";
  os << "  store_fbits_into(out, v);\n";
  os << "}\n";
  os << "template <int N>\n";
  os << "static inline void create_lbits_of_fbits(sail_bits_field<N> *p, fbits v,\n";
  os << "                                         uint64_t, bool) {\n";
  os << "  store_fbits_into(p, v);\n";
  os << "}\n";
  os << "template <int N>\n";
  os << "static inline void recreate_lbits_of_fbits(sail_bits_field<N> *p, fbits v,\n";
  os << "                                           uint64_t, bool) {\n";
  os << "  store_fbits_into(p, v);\n";
  os << "}\n";
  os << "#endif\n";
  os << "\n";
  os << "namespace " << opts.ns << " {\n";
  os << "\n";
  // Qualified calls skip ADL. Keep the field overloads visible alongside
  // any lbits helpers an application defines in the model namespace.
  os << "using ::bits_to_bytes;\n";
  os << "using ::bytes_to_bits;\n\n";

  // ---- Anonymous tuple collection -----------------------------------
  //
  // Walk every function's param/return types and register any
  // anonymous tuples we encounter. The resulting struct
  // definitions are emitted ahead of the class so method
  // signatures can reference them by name.
  AnonTupleRegistry anon_tuples;
  scan_anon_tuples(mod, cpp_abi, interner, anon_tuples);

  // (Anonymous tuple struct definitions are emitted after structs/
  // enums/unions below, because some tuples reference named struct
  // types that need to be declared first.)

  // Sail enum types — one C++ `enum` per entry in cpp_abi.enum_info.
  // Emitted with explicit tag values so the constants match what
  // sailc bakes into the .o's ConstInt instructions. OCaml Sail
  // emits the same names, so hand-written extern code that writes
  // `case Kind_zSomezIbzK:` keeps compiling.
  if (!cpp_abi.enum_info.empty()) {
    os << "// Sail enum types.\n";
    for (const auto &kv : cpp_abi.enum_info) {
      std::string enum_name = zencode(interner.str(Symbol{kv.first}));
      // LLVM stores enum fields as Sail ints, including in arrays.
      os << "enum " << enum_name << " : __int128 {\n";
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
  for (const auto &[uid, variants] : cpp_abi.union_info) {
    for (const auto &payload : variants) {
      for (const auto &pt : payload) {
        if (pt.k == SKind::Tuple && pt.struct_name_id != 0 &&
            cpp_abi.struct_info.contains(pt.struct_name_id))
          unions_needing_structs.insert(uid);
      }
    }
  }

  // Lambda to emit a single union definition (shared by both passes).
  auto emit_union_def = [&](u32 uid,
                            const std::vector<std::vector<SType>> &variants) {
    std::string union_name = zencode(interner.str(Symbol{uid}));
    auto tmpl = cpp_abi.union_templates.find(uid);
    bool instance = tmpl != cpp_abi.union_templates.end();
    auto nit = cpp_abi.union_variant_names.find(instance ? tmpl->second : uid);
    bool has_variants = nit != cpp_abi.union_variant_names.end();
    // Kind enum
    if (has_variants && !instance) {
      os << "enum Kind_" << union_name << " {\n";
      for (size_t i = 0; i < nit->second.size(); i++)
        os << "  Kind_" << zencode(interner.str(nit->second[i])) << " = " << i
           << ",\n";
      os << "};\n";
    }
    u64 payload_sz = 8;
    auto pit = cpp_abi.union_payload_size.find(uid);
    if (pit != cpp_abi.union_payload_size.end())
      payload_sz = pit->second;
    if (payload_sz == 0)
      payload_sz = 1;
    os << "struct " << union_name << " {\n";
    os << "  int64_t kind;\n";
    os << "  union alignas(16) {\n";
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
          if ((pt.k == SKind::FBits || pt.k == SKind::FInt) && pt.width > 0)
            w = pt.width;
          if (pt.k == SKind::FBits || pt.k == SKind::FInt ||
              pt.k == SKind::Bool || pt.k == SKind::Unit)
            pty = "sail_bits_field<" + std::to_string(w) + ">";
          else {
            std::string tmp;
            if (cpp_type_for(pt, &mod, &cpp_abi, &interner, &tmp, nullptr))
              pty = tmp;
            else
              pty = "std::array<uint8_t, " + std::to_string(payload_sz) + ">";
          }
          os << "    " << pty << " " << vn << ";\n";
          for (const char *a : {"b", "i"})
            os << "    " << pty << " " << vn << "zI" << a << "zK;\n";
        } else {
          os << "    struct {\n";
          for (size_t ei = 0; ei < ptys.size(); ei++) {
            std::string ety;
            if (!cpp_type_for(ptys[ei], &mod, &cpp_abi, &interner, &ety,
                              nullptr))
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

  // Unified struct + union topological emission.
  //
  // Sail's record types (structs) and tagged unions can reference
  // each other by value in their fields / variant payloads. The
  // emitted C++ header must place every referenced type definition
  // BEFORE its use — no forward declarations, because the payload
  // layout (size / alignment) has to be known to the enclosing
  // type.
  //
  // Walk the graph of (struct_id, union_id) -> referenced
  // (struct_id, union_id), topologically order it, and emit in that
  // order. The (void)unions_needing_structs mark keeps the earlier
  // classification silent-legal even though the unified sort below
  // renders it redundant.
  (void)unions_needing_structs;
  if (!cpp_abi.struct_info.empty() || !cpp_abi.union_info.empty()) {
    os << "// Sail user-defined types (structs + tagged unions), emitted\n"
          "// in dependency order so every referenced type is fully\n"
          "// defined before its use.\n";
    // Collect referenced user-type ids from an SType. Walks through
    // Vector element types to reach the underlying struct/union.
    auto collect_deps_from_type = [&](const SType &t, std::vector<u32> *out) {
      const SType *cur = &t;
      while (cur->k == SKind::Vector && cur->n_elems && cur->elems)
        cur = &cur->elems[0];
      u32 sid = cur->struct_name_id;
      if (sid == 0)
        return;
      if (cur->k == SKind::Tuple && cpp_abi.struct_info.contains(sid))
        out->push_back(sid);
      else if (cur->k == SKind::Union && cpp_abi.union_info.contains(sid))
        out->push_back(sid);
    };
    auto collect_deps = [&](u32 id, std::vector<u32> *out) {
      if (auto sit = cpp_abi.struct_info.find(id); sit != cpp_abi.struct_info.end()) {
        for (const auto &f : sit->second)
          collect_deps_from_type(f.type, out);
      } else if (auto uit = cpp_abi.union_info.find(id); uit != cpp_abi.union_info.end()) {
        for (const auto &payload : uit->second)
          for (const auto &pt : payload)
            collect_deps_from_type(pt, out);
      }
    };
    std::unordered_map<u32, int> state;
    std::vector<u32> emit_order;
    std::function<void(u32)> visit = [&](u32 id) {
      auto it = state.find(id);
      if (it != state.end())
        return; // mark=1 handles mutual cycles; mark=2 handles done
      state[id] = 1;
      std::vector<u32> deps;
      collect_deps(id, &deps);
      for (u32 d : deps)
        visit(d);
      state[id] = 2;
      emit_order.push_back(id);
    };
    for (const auto &kv : cpp_abi.struct_info)
      visit(kv.first);
    for (const auto &kv : cpp_abi.union_info)
      visit(kv.first);
    for (u32 id : emit_order) {
      if (auto sit = cpp_abi.struct_info.find(id);
          sit != cpp_abi.struct_info.end()) {
        std::string name = zencode(interner.str(Symbol{id}));
        bool wide = cpp_abi.wide_extern_records.contains(id);
        os << "struct " << name << " {\n";
        if (wide)
          os << "  struct storage {\n";
        for (const auto &f : sit->second)
          os << (wide ? "    " : "  ")
             << render_field_decl(f.type, zencode(interner.str(f.name)), &mod,
                                  &cpp_abi, &interner)
             << ";\n";
        if (sit->second.empty())
          os << "  char __sail_struct_padding = 0;\n";
        if (wide) {
          // A hand-written extern can pass &result.field to a helper
          // taking lbits*. Convert at the boundary, keeping the native
          // storage layout intact in registers and the object file.
          std::string fields;
          for (const auto &f : sit->second) {
            if (!fields.empty())
              fields += ", ";
            fields += zencode(interner.str(f.name));
          }
          os << "    operator " << name << "() const { return {" << fields
             << "}; }\n  };\n";
          for (const auto &f : sit->second) {
            std::string field = zencode(interner.str(f.name));
            if (CppAbiMetadata::lbits_result(f.type))
              os << "  lbits";
            else if (f.type.k == SKind::Tuple &&
                     cpp_abi.wide_extern_records.contains(f.type.struct_name_id))
              os << "  " << zencode(interner.str(Symbol{f.type.struct_name_id}));
            else
              os << "  decltype(storage::" << field << ")";
            os << " " << field << " = {};\n";
          }
          os << "  operator storage() const { return {" << fields << "}; }\n";
        }
        os << "};\n";
      } else if (auto uit = cpp_abi.union_info.find(id);
                 uit != cpp_abi.union_info.end()) {
        emit_union_def(id, uit->second);
      }
    }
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
  if (!cpp_abi.union_info.empty()) {
    os << "// OCaml Sail parameterized type name compatibility.\n";
    os << "// OCaml Sail mangles `option<b>` as `zoptionzIbzK`.\n";
    os << "// We emit empty derived structs so `struct zoptionzIbzK`\n";
    os << "// is a valid type with the same layout as our `zoption`.\n";
    for (const auto &[uid, _variants] : cpp_abi.union_info) {
      std::string base = zencode(interner.str(Symbol{uid}));
      for (const char *abbrev : {"b", "i"}) {
        os << "struct " << base << "zI" << abbrev << "zK : " << base
           << " {};\n";
      }
      auto nit = cpp_abi.union_variant_names.find(uid);
      if (nit != cpp_abi.union_variant_names.end()) {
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
        cpp_type_for(ty.elems[i], &mod, &cpp_abi, &interner, &ety,
                     &anon_tuples);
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
  for (u64 a : cpp_abi.state_layout.field_aligns)
    max_align = std::max(max_align, a);
  if (max_align > 8)
    os << "struct alignas(" << max_align << ") ModelState {\n";
  else
    os << "struct ModelState {\n";
  // Share the C++ exception flag with Sail catch handlers.
  auto field_name = [&](Symbol reg) {
    if (reg == cpp_abi.pending_exception_register)
      return std::string("have_exception");
    return zencode(interner.str(reg));
  };
  for (size_t ri = 0; ri < mod.registers.size(); ri++) {
    const auto &r = mod.registers[ri];
    u64 sz = (ri < cpp_abi.state_layout.field_sizes.size())
                 ? cpp_abi.state_layout.field_sizes[ri]
                 : 0;
    u64 al = (ri < cpp_abi.state_layout.field_aligns.size())
                 ? cpp_abi.state_layout.field_aligns[ri]
                 : 0;
    os << "  "
       << render_field_decl(r.ty, field_name(r.name), &mod, &cpp_abi,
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
  // LLVM-computed layout the lowering pass left in
  // cpp_abi.state_layout, so any drift between the two surfaces
  // surfaces a hard C++ compile error rather than silent runtime
  // memory corruption. Skipped only when state_layout is empty
  // (e.g. dump-only paths that don't run codegen).
  if (!cpp_abi.state_layout.field_offsets.empty() ||
      cpp_abi.state_layout.size > 0) {
    os << "// Layout assertions vs. the .o's %ModelState. Drift\n";
    os << "// between this header and the codegen layer is a hard\n";
    os << "// compile error here.\n";
    os << "static_assert(sizeof(ModelState) == " << cpp_abi.state_layout.size
       << ", \"ModelState size mismatch with .o\");\n";
    for (size_t i = 0,
                n = std::min(mod.registers.size(),
                             cpp_abi.state_layout.field_offsets.size());
         i < n; i++) {
      os << "static_assert(offsetof(ModelState, "
         << field_name(mod.registers[i].name)
         << ") == " << cpp_abi.state_layout.field_offsets[i]
         << ", \"offset of "
         << field_name(mod.registers[i].name) << "\");\n";
    }
    os << "\n";
  }

  std::string state_qual = "::" + opts.ns + "::ModelState";
  std::string state_ptr = state_qual + " *";
  std::string class_ptr = "::" + opts.ns + "::" + opts.class_name + " *";

  // ---- C++ forward declarations bound to .o symbol names -----------------
  //
  // Each Sail-defined function is exposed by the .o as
  //   <ret> zencode(name)(ModelState*, args...)
  // Declare them here so the inline method bodies below can call them.
  // These are not valid `extern "C"` declarations once a signature
  // mentions C++-only wrapper types such as sail_bits_field<N> or a
  // generated tuple struct. Keep normal C++ linkage and pin the linker
  // symbol spelling with an asm label instead.
  os << "} // namespace " << opts.ns << "\n\n";
  os << "namespace " << opts.ns << "::sail_abi_detail {\n";
  for (const auto &fn : mod.functions) {
    if (!is_exported_fn(interner.str(fn.name)))
      continue;
    std::string ret_cpp;
    if (!cpp_type_for(fn.return_ty, &mod, &cpp_abi, &interner, &ret_cpp,
                      &anon_tuples))
      continue;
    bool params_ok = true;
    for (const auto &p : fn.param_tys) {
      std::string tmp;
      if (!cpp_type_for(p, &mod, &cpp_abi, &interner, &tmp, &anon_tuples)) {
        params_ok = false;
        break;
      }
    }
    if (!params_ok)
      continue;
    std::string param_list;
    auto bridge = cpp_abi.bit_bridges.find(fn.name.id);
    bool indirect = bridge != cpp_abi.bit_bridges.end();
    render_param_list(fn.param_tys, state_qual, &param_list, &mod, &cpp_abi,
                      &interner, &anon_tuples, indirect);
    std::string sym = zencode(interner.str(fn.name));
    const auto &link_name = indirect ? bridge->second : sym;
    bool sret = (fn.return_ty.k == SKind::Tuple && fn.return_ty.n_elems > 2) ||
                fn.return_ty.k == SKind::Union ||
                CppAbiMetadata::indirect_bits(fn.return_ty);
    if (sret) {
      std::string sret_param = ret_cpp + " *__sret";
      if (!param_list.empty())
        sret_param += ", ";
      os << "  void " << sym << "(" << sret_param
         << param_list << ") asm(\"" << link_name << "\");\n";
    } else {
      os << "  " << ret_cpp << " " << sym << "("
         << param_list << ") asm(\"" << link_name << "\");\n";
    }
  }
  os << "} // namespace " << opts.ns << "::sail_abi_detail\n\n";
  os << "namespace " << opts.ns << " {\n\n";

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
  // Top-level lets are immutable and already inlined in compiled Sail.
  // Expose them without adding per-instance storage to the model.
  for (const auto &c : cpp_abi.constants) {
    using Kind = CppAbiMetadata::SailCppKind;
    os << "  static constexpr " << ocaml_sail_cpp_type(c.kind) << " "
       << zencode(interner.str(c.name)) << " = {";
    if (c.kind == Kind::Lbits) {
      os << c.width << ", {";
      for (u64 word : c.words)
        os << word << "ULL, ";
      os << "}";
    } else if (c.kind == Kind::Fbits)
      os << u64(c.value) << "ULL";
    else if (c.kind == Kind::Bool)
      os << (c.value ? "true" : "false");
    else if (c.value == INT64_MIN)
      os << "INT64_MIN";
    else
      os << c.value;
    os << "};\n";
  }
  // OCaml Sail compatibility fields and lifecycle methods.
  os << "  struct zexception *current_exception = nullptr;\n";
  if (!cpp_abi.pending_exception_register.valid())
    os << "  bool have_exception = false;\n";
  os << "  sail_string *throw_location = nullptr;\n";
  if (has_exception_union)
    os << "  bool owns_current_exception_ = false;\n";
  os << "  bool owns_throw_location_ = false;\n";
  os << "\n";
  // OCaml Sail lifecycle stubs + register init alias.
  os << "  void model_init() {\n";
  if (has_exception_union) {
    os << "    if (!current_exception) {\n";
    os << "      current_exception = new zexception{};\n";
    os << "      owns_current_exception_ = true;\n";
    os << "    }\n";
  }
  os << "    if (!throw_location) {\n";
  os << "      throw_location = new sail_string(nullptr);\n";
  os << "      owns_throw_location_ = true;\n";
  os << "    }\n";
  os << "    have_exception = false;\n";
  os << "    zsail_register_init();\n";
  os << "  }\n";
  os << "  void model_fini() {\n";
  if (has_exception_union) {
    os << "    if (owns_current_exception_) {\n";
    os << "      delete current_exception;\n";
    os << "      current_exception = nullptr;\n";
    os << "      owns_current_exception_ = false;\n";
    os << "    }\n";
  }
  os << "    if (owns_throw_location_) {\n";
  os << "      delete throw_location;\n";
  os << "      throw_location = nullptr;\n";
  os << "      owns_throw_location_ = false;\n";
  os << "    }\n";
  os << "    have_exception = false;\n";
  os << "  }\n";
  // OCaml Sail names the register-init function
  // `initialize_registers` which zencode-s to
  // `zinitializze_registers` (z→zz). sailc calls it
  // `sail_register_init` → `zsail_register_init`. Alias so
  // existing system simulator code compiles.
  os << "  void zinitializze_registers(unit = UNIT) { zsail_register_init(); "
        "}\n";
  os << "\n";

  // Offer the same output-pointer convention as the upstream C++
  // backend while retaining the native value-returning overload.
  auto emit_bits_out = [&](const std::string &name, const std::string &ret,
                           const std::string &params, const std::string &args) {
    for (const auto &dst : {std::string("lbits"), ret}) {
      os << "  void " << name << "(" << dst << " *rop";
      if (!params.empty())
        os << ", " << params;
      os << ") { *rop = " << name << "(" << args << "); }\n";
    }
  };

  // One inline method definition per Sail function. The body is a
  // one-line forward into the extern "C" symbol declared above,
  // passing `static_cast<ModelState *>(this)` as the state pointer.
  // Functions whose param/return types include shapes the type
  // mapper can't render yet are skipped with a TODO marker.
  auto emit_method_def = [&](std::string_view name, u32 name_id,
                             const std::vector<SType> &params,
                             const SType &ret) {
    std::string ret_cpp;
    if (!cpp_type_for(ret, &mod, &cpp_abi, &interner, &ret_cpp,
                      &anon_tuples)) {
      os << "  // TODO: unsupported return type for `" << name << "`\n";
      return;
    }
    bool params_ok = true;
    for (const auto &p : params) {
      std::string tmp;
      if (!cpp_type_for(p, &mod, &cpp_abi, &interner, &tmp, &anon_tuples)) {
        params_ok = false;
        break;
      }
    }
    if (!params_ok) {
      os << "  // TODO: unsupported parameter type for `" << name << "`\n";
      return;
    }
    std::string param_list;
    render_param_list(params, /*state_qual=*/"", &param_list, &mod, &cpp_abi,
                      &interner, &anon_tuples);
    // Check if the stored Sail signature has unit params that sailc
    // elided from the SIR. If so, append them as defaults so
    // both `m.zstep()` and `m.zstep(UNIT)` compile.
    auto vit = cpp_abi.externs.find(name_id);
    if (vit != cpp_abi.externs.end()) {
      size_t sir_params = params.size();
      const auto &val_kinds = vit->second.sail_sig.params;
      size_t val_non_unit = 0;
      for (auto k : val_kinds)
        if (k != CppAbiMetadata::SailCppKind::Unit)
          val_non_unit++;
      if (val_non_unit == sir_params) {
        for (auto k : val_kinds) {
          if (k == CppAbiMetadata::SailCppKind::Unit) {
            if (!param_list.empty())
              param_list += ", ";
            param_list += "unit = UNIT";
          }
        }
      }
    }
    bool sret = (ret.k == SKind::Tuple && ret.n_elems > 2) ||
                ret.k == SKind::Union || CppAbiMetadata::indirect_bits(ret);
    std::string zname = zencode(name);
    std::string call_args;
    if (sret)
      call_args = "&__result, ";
    call_args += "static_cast<" + state_ptr + ">(this)";
    for (size_t i = 0; i < params.size(); i++) {
      call_args += CppAbiMetadata::indirect_bits(params[i]) ? ", &arg" : ", arg";
      call_args += std::to_string(i);
    }
    os << "  " << ret_cpp << " " << zname << "(" << param_list << ") {\n";
    if (sret) {
      os << "    " << ret_cpp << " __result = {};\n";
      os << "    sail_abi_detail::" << zname << "(" << call_args << ");\n";
      os << "    return __result;\n";
    } else {
      os << "    return sail_abi_detail::" << zname << "(" << call_args
         << ");\n";
    }
    os << "  }\n";
    if (CppAbiMetadata::lbits_result(ret) &&
        name.find('$') == std::string_view::npos) {
      std::string args;
      for (size_t i = 0; i < params.size(); ++i)
        args += (i ? ", arg" : "arg") + std::to_string(i);
      emit_bits_out(zname, ret_cpp, param_list, args);
    }
  };

  // Sailc-implemented Sail functions become class methods.
  for (const auto &fn : mod.functions) {
    std::string_view raw_name = interner.str(fn.name);
    if (!is_exported_fn(raw_name))
      continue;
    emit_method_def(raw_name, fn.name.id, fn.param_tys, fn.return_ty);
  }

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

    // First pass: collect specializations by their erased public C++
    // parameter types. Multiple monomorphized functions can collapse
    // to the same public signature; when they also agree on visible
    // return type and may-throw behavior, we still want one base-name
    // wrapper instead of exposing only mangled specialized names.
    struct AliasEntry {
      std::string full_name, ret_cpp, param_decl, arg_pass;
      bool may_throw = false;
      bool wide_return = false;
    };
    // key = base_name + ":" + param_type_key
    std::unordered_map<std::string, std::vector<AliasEntry>> alias_groups;
    for (const auto &fn : mod.functions) {
      std::string raw_name(interner.str(fn.name));
      if (!is_exported_fn(raw_name))
        continue;
      std::string full_name = zencode(interner.str(fn.name));
      auto pos = full_name.find(spec_sep);
      if (pos == std::string::npos)
        continue;
      std::string base_raw = raw_name.substr(0, raw_name.find('$'));
      std::string base = full_name.substr(0, pos);
      std::string ret_cpp;
      if (!cpp_type_for(fn.return_ty, &mod, &cpp_abi, &interner, &ret_cpp,
                        &anon_tuples))
        continue;
      bool ok = true;
      std::string param_decl, arg_pass, param_key;
      for (size_t i = 0; i < fn.param_tys.size(); i++) {
        std::string pty;
        if (!cpp_type_for(fn.param_tys[i], &mod, &cpp_abi, &interner, &pty,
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
          {full_name, ret_cpp, param_decl, arg_pass,
           may_throw_names.contains(base_raw),
           CppAbiMetadata::lbits_result(fn.return_ty)});
    }
    // Emit one alias per erased public signature. If a group contains
    // multiple equivalent specializations, pick a canonical
    // representative. Only skip groups that are genuinely ambiguous
    // at the public API level.
    for (const auto &[key, entries] : alias_groups) {
      const AliasEntry *e = &entries[0];
      bool ambiguous = false;
      for (size_t i = 1; i < entries.size(); i++) {
        if (entries[i].ret_cpp != e->ret_cpp ||
            entries[i].may_throw != e->may_throw) {
          ambiguous = true;
          break;
        }
        if (entries[i].full_name.size() < e->full_name.size() ||
            (entries[i].full_name.size() == e->full_name.size() &&
             entries[i].full_name < e->full_name)) {
          e = &entries[i];
        }
      }
      if (ambiguous)
        continue;
      std::string base = key.substr(0, key.find(':'));
      // Only throwing functions wrap the Sail result in an extra
      // (value, exception tag) pair. Forward ordinary tuples intact.
      if (e->may_throw) {
        os << "  auto " << base << "(" << e->param_decl << ") {\n";
        os << "    auto __ret = " << e->full_name << "(" << e->arg_pass << ");\n";
        os << "    if (__ret.ztup1 != 0) {\n";
        os << "      have_exception = true;\n";
        if (cpp_abi.exception_register.valid()) {
          os << "      if (current_exception)\n";
          os << "        *current_exception = "
             << zencode(interner.str(cpp_abi.exception_register)) << ";\n";
        }
        os << "    }\n";
        os << "    return __ret.ztup0;\n";
        os << "  }\n";
      } else {
        os << "  " << e->ret_cpp << " " << base << "(" << e->param_decl
           << ") { return " << e->full_name << "(" << e->arg_pass << "); }\n";
        if (e->wide_return)
          emit_bits_out(base, e->ret_cpp, e->param_decl, e->arg_pass);
      }
    }
    os << "\n";
  }

  // User-provided externs (hand-written member methods like
  // sail-x86's `Model::z__read_mem`). These are declared with
  // OCaml Sail's C++ type conventions (sail_int for Sail int,
  // lbits for wide bits, out-pointer for int/wide-bits returns)
  // so the hand-written extern code can define them without
  // modification. Only populated when --cpp mode
  // is active.
  // Also declare methods for val declarations that have Sail-level
  // type sigs in cpp_abi.externs but weren't discovered by
  // lazy_declare_callee — these are hand-written methods called
  // by other hand-written methods, not by the .o. Without this,
  // functions like `z__f32_compare` (called from hand-written
  // x86-externals-common.cpp but never from Sail code) would be
  // missing from the class.
  std::unordered_set<u32> already_declared;
  for (const auto &fn : mod.functions)
    already_declared.insert(fn.name.id);
  // Also mark extern ABI records and
  // val declarations whose BASE name matches a Sail-defined
  // function (to prevent duplicates: the module_.functions loop
  // declares via the specialized name but the extern ABI uses
  // the base name).
  for (const auto &[vid, ext] : cpp_abi.externs) {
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
  for (const auto &[name_id, ext] : cpp_abi.externs) {
    if (already_declared.contains(name_id))
      continue;
    const auto &sig = ext.sail_sig;
    // Fall back to the native SIR signature when the Sail-level
    // kind vector is empty but the callsite (which drives
    // native_params) saw real args. Happens for builtins whose
    // val spec lives in a $include'd prelude file sailc doesn't
    // parse (e.g. float/nan.sail's `float_is_qnan : fp_bits ->
    // bool`): sail_sig.params stays empty, so the method would
    // emit as zero-arg while the asm wrapper below still calls
    // `self->zfoo(arg0)`, tripping the C++ arity check.
    bool use_native = sig.params.empty() && !ext.native_params.empty();
    bool has_rop = !use_native && sig.ret_by_pointer;
    std::string ret_cpp;
    if (has_rop) {
      ret_cpp = "void";
    } else if (!use_native && sig.ret == CppAbiMetadata::SailCppKind::Other &&
               sig.ret_sir_type.k == SKind::Tuple &&
               sig.ret_sir_type.struct_name_id == 0 &&
               sig.ret_sir_type.n_elems > 0) {
      // Anonymous tuple return — use the OCaml Sail tuple name.
      ret_cpp = "struct " + ocaml_tuple_name(sig.ret_sir_type);
    } else if (use_native) {
      std::string s;
      if (cpp_type_for(ext.native_ret, &mod, &cpp_abi, &interner, &s))
        ret_cpp = s;
      else
        ret_cpp = "int64_t";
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
    if (use_native) {
      for (size_t i = 0; i < ext.native_params.size(); i++) {
        if (!first)
          os << ", ";
        std::string s;
        if (!cpp_type_for(ext.native_params[i], &mod, &cpp_abi, &interner, &s))
          s = "int64_t";
        os << s << " arg" << i;
        first = false;
      }
    } else {
      for (size_t i = 0; i < sig.params.size(); i++) {
        if (!first)
          os << ", ";
        u32 pid = i < sig.param_name_ids.size() ? sig.param_name_ids[i] : 0;
        os << ocaml_sail_cpp_type(sig.params[i], pid, &interner) << " arg" << i;
        first = false;
      }
    }
    os << ");\n";
    if (has_rop && sig.ret == CppAbiMetadata::SailCppKind::Lbits) {
      // Register storage omits the lbits length. Return through a
      // temporary and copy the payload into the destination field.
      auto method = zencode(interner.str(Symbol{name_id}));
      os << "  template <int N, class... Args> void " << method
         << "(sail_bits_field<N> *rop, Args... args) {\n";
      os << "    lbits value = {};\n";
      os << "    " << method << "(&value, args...);\n";
      os << "    *rop = value;\n";
      os << "  }\n";
    }
  }

  os << "};\n";
  os << "\n";

  // ---- Reverse trampolines for user-provided externs ----------------
  //
  // When --cpp is active, the .o calls user externs
  // with a state pointer prepended: `<ret> <sym>(state, args...)`.
  // The user defines them as member methods on the C++ class:
  // `<ret> Class::z<name>(args...)`. We bridge the two here:
  // emit `extern "C" __attribute__((weak)) <ret> <sym>(...) { ... }`
  // for each discovered extern ABI entry. Marked `weak` so the
  // function is always emitted (not DCE'd like `inline` would be)
  // but multiple TUs including this header don't cause duplicate
  // definition errors.
  bool have_native_externs = false;
  for (const auto &[_, ext] : cpp_abi.externs) {
    if (ext.has_native_symbol()) {
      have_native_externs = true;
      break;
    }
  }
  if (have_native_externs) {
    os << "struct OcamlUnionBuf { int64_t kind; uint8_t payload[256]; };\n\n";
    os << "} // namespace " << opts.ns << "\n\n";
    os << "// Reverse trampolines: .o native types <-> OCaml Sail C++ types.\n";
    os << "namespace " << opts.ns << "::sail_abi_detail {\n";
    for (const auto &[_, ext] : cpp_abi.externs) {
      if (!ext.has_native_symbol())
        continue;
      const auto &ue = ext;
      std::string native_ret;
      if (!cpp_type_for(ue.native_ret, &mod, &cpp_abi, &interner, &native_ret,
                        &anon_tuples))
        continue;
      std::string native_params;
      if (!render_param_list(ue.native_params, state_qual, &native_params, &mod,
                             &cpp_abi, &interner, &anon_tuples))
        continue;

      const auto &sig = ue.sail_sig;
      auto ret_kind = sig.ret;
      u32 ret_name_id2 = sig.ret_name_id;
      const auto &param_kinds = sig.params;

      std::string fwd = ue.native_symbol;
      std::string method = zencode(ue.raw_name);
      // LLVM uses sret for every named record at the extern boundary,
      // even when the C++ method returns that record by value.
      bool has_rop = sig.ret_by_pointer;
      bool use_sret = ue.native_sret;
      if (use_sret) {
        os << "__attribute__((weak)) void " << fwd << "("
           << native_ret << " *__sret, " << native_params << ") asm(\""
           << fwd << "\");\n";
        os << "__attribute__((weak)) void " << fwd << "("
           << native_ret << " *__sret, " << native_params << ") {\n";
      } else {
        os << "__attribute__((weak)) " << native_ret << " " << fwd << "("
           << native_params << ") asm(\"" << fwd << "\");\n";
        os << "__attribute__((weak)) " << native_ret << " " << fwd << "("
           << native_params << ") {\n";
      }
      os << "  auto *self = reinterpret_cast<" << class_ptr << ">(state);\n";

      std::string method_args;
      if (has_rop) {
        std::string rop_type =
            ocaml_sail_out_ptr_type(ret_kind, ret_name_id2, &interner);
        if (ret_kind == CppAbiMetadata::SailCppKind::Union) {
          os << "  " << "::" << opts.ns << "::OcamlUnionBuf __rop_buf = {};\n";
          os << "  auto *__rop = reinterpret_cast<" << rop_type
             << " *>(&__rop_buf);\n";
          method_args = "__rop";
        } else {
          os << "  " << rop_type << " __rop = {};\n";
          method_args = "&__rop";
        }
      }
      std::vector<u32> sail_param_name_ids;
      sail_param_name_ids = sig.param_name_ids;
      size_t sir_idx = 0;
      for (size_t si = 0; si < param_kinds.size(); si++) {
        if (!method_args.empty())
          method_args += ", ";
        auto pk = param_kinds[si];
        u32 pk_name =
            si < sail_param_name_ids.size() ? sail_param_name_ids[si] : 0;
        if (pk == CppAbiMetadata::SailCppKind::Unit) {
          method_args += "UNIT";
        } else if (pk == CppAbiMetadata::SailCppKind::SailInt &&
                   sir_idx < ue.native_params.size()) {
          method_args += "&arg" + std::to_string(sir_idx++);
        } else if (pk == CppAbiMetadata::SailCppKind::Lbits &&
                   sir_idx < ue.native_params.size()) {
          method_args += "arg" + std::to_string(sir_idx);
          sir_idx++;
        } else if (pk == CppAbiMetadata::SailCppKind::Enum &&
                   sir_idx < ue.native_params.size()) {
          std::string enum_name =
              pk_name ? ("enum " + zencode(interner.str(Symbol{pk_name})))
                      : "int64_t";
          method_args += "static_cast<" + enum_name + ">(arg" +
                         std::to_string(sir_idx++) + ")";
        } else if (sir_idx < ue.native_params.size()) {
          method_args += "arg" + std::to_string(sir_idx++);
        } else {
          method_args += "UNIT";
        }
      }
      for (; sir_idx < ue.native_params.size(); sir_idx++) {
        if (!method_args.empty())
          method_args += ", ";
        method_args += "arg" + std::to_string(sir_idx);
      }

      bool returns_value =
          !has_rop && native_ret != "void" && native_ret != "unit";
      os << "  ";
      if (returns_value)
        os << "auto __result = ";
      os << "self->" << method << "(" << method_args << ");\n";
      if (cpp_abi.pending_exception_register.valid()) {
        os << "  if (self->have_exception && self->current_exception)\n";
        os << "    self->" << zencode(interner.str(cpp_abi.exception_register))
           << " = *self->current_exception;\n";
      }
      if (returns_value)
        os << (use_sret ? "  *__sret = __result;\n" : "  return __result;\n");

      if (has_rop) {
        if (ret_kind == CppAbiMetadata::SailCppKind::SailInt) {
          os << "  return __rop[0];\n";
        } else if (ret_kind == CppAbiMetadata::SailCppKind::Lbits ||
                   ret_kind == CppAbiMetadata::SailCppKind::Struct) {
          os << "  *__sret = __rop;\n";
        } else {
          os << "  " << native_ret << " __ret = {};\n";
          os << "  __ret.kind = __rop_buf.kind;\n";
          os << "  memcpy(&__ret.variants, "
                "((char*)&__rop_buf) + offsetof(" << native_ret << ", variants), "
                "sizeof(__ret.variants));\n";
          if (use_sret)
            os << "  *__sret = __ret;\n";
          else
            os << "  return __ret;\n";
        }
      } else if (native_ret == "unit") {
        os << "  return UNIT;\n";
      }
      os << "}\n\n";
    }
    os << "} // namespace " << opts.ns << "::sail_abi_detail\n\n";
    os << "namespace " << opts.ns << " {\n";
  }

  os << "} // namespace " << opts.ns << "\n";
  os << "\n";
  os << "#endif\n";
  return os.str();
}

} // namespace sail
