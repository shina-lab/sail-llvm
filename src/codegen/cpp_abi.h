#ifndef SAIL_CODEGEN_CPP_ABI_H
#define SAIL_CODEGEN_CPP_ABI_H

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "ir/sir.h"
#include "support/intern.h"

namespace sail {

// C++ wrapper/header metadata derived from sema + lowering. This is
// consumed by cpp_emit.cc and intentionally kept separate from SModule
// so the core IR stays focused on executable lowering state.
struct CppAbiMetadata {
  // C++ sees fixed-width bitvectors as structs, LLVM as iN. Pass the
  // wide ones by pointer at the C++ boundary so their calling conventions
  // cannot disagree about which registers or stack slots carry the bits.
  static bool indirect_bits(const SType &t) {
    return t.k == SKind::FBits && t.width > 64;
  }
  // Match the inline buffer in the runtime lbits struct.
  static constexpr u32 lbits_words = 16;
  static bool lbits_result(const SType &t) {
    return indirect_bits(t) && t.width <= lbits_words * 64;
  }
  std::unordered_map<u32, std::string> bit_bridges;

  // LLVM-computed layout of ModelState. This is stamped into the C++
  // header as `static_assert`s so the wrapper's field layout matches
  // the object file byte-for-byte.
  struct StateLayout {
    std::vector<u64> field_offsets;
    std::vector<u64> field_sizes;
    std::vector<u64> field_aligns;
    u64 size = 0;
  };
  StateLayout state_layout;

  struct StructFieldInfo {
    Symbol name;
    SType type;
  };
  std::unordered_map<u32, std::vector<StructFieldInfo>> struct_info;
  // Only records crossing an extern boundary need a public lbits view
  // in addition to the inline bitvector storage used by LLVM.
  std::unordered_set<u32> wide_extern_records;

  bool mark_extern_record(const SType &t) {
    if (t.k != SKind::Tuple || !t.struct_name_id)
      return lbits_result(t);
    bool wide = false;
    for (u32 i = 0; i < t.n_elems; ++i)
      wide |= mark_extern_record(t.elems[i]);
    if (wide)
      wide_extern_records.insert(t.struct_name_id);
    return wide;
  }

  struct EnumVariantInfo {
    Symbol name;
    i64 tag = 0;
  };
  std::unordered_map<u32, std::vector<EnumVariantInfo>> enum_info;

  // Wrapper-facing union payload types, parallel to union_variant_names.
  // This is separate from SModule::union_info so cpp_emit does not need
  // to depend on core IR/lowering tables directly.
  std::unordered_map<u32, std::vector<std::vector<SType>>> union_info;
  // Concrete instances reuse the template's variant names and tag enum.
  std::unordered_map<u32, u32> union_templates;
  std::unordered_map<u32, std::vector<Symbol>> union_variant_names;
  std::unordered_map<u32, u64> union_payload_size;
  Symbol exception_register; // ModelState field holding the thrown exception
  Symbol pending_exception_register; // ModelState flag for C++ externs
  std::unordered_set<u32> may_throw_funcs;
  // Source-level callable names that should be surfaced through the
  // generated C++ wrapper. Specializations inherit visibility from
  // their unspecialized base name.
  std::unordered_set<u32> exported_funcs;

  // OCaml Sail C++ type classification for a single value (param or
  // return). Used by the wrapper emitter to generate method
  // declarations that match the OCaml Sail C++ convention.
  enum class SailCppKind : u8 {
    MachInt, // Bounded integer constant -> int64_t
    SailInt, // Sail `int` -> C++ `sail_int` (pointer-passing)
    Lbits,   // Sail `bits('n)` (polymorphic) or bits(>64) -> `lbits`
    Fbits,   // Sail `bits(N<=64)` -> `uint64_t`
    Bool,    // -> `bool`
    Unit,    // -> `unit`
    Str,     // -> `sail_string`
    Struct,  // named struct
    Enum,    // named enum
    Union,   // tagged union
    Other,   // everything else
  };

  struct LetConstant {
    Symbol name;
    SailCppKind kind;
    i64 value;
    u32 width = 0;
    std::vector<u64> words = {}; // Lbits, low word first
  };
  std::vector<LetConstant> constants;

  // OCaml Sail C++ wrapper signature for one callable symbol.
  struct SailCppSig {
    SailCppKind ret = SailCppKind::Other;
    bool ret_by_pointer = false; // The C++ method takes a leading rop.
    u32 ret_name_id = 0;
    SType ret_sir_type;
    std::vector<SailCppKind> params;
    std::vector<u32> param_name_ids;
    std::vector<SType> param_sir_types;
  };

  // Complete wrapper/native ABI description for one `val` declaration.
  // `sail_sig` is always populated from sema. `native_*` are filled in
  // once lowering sees a real call edge to the user-provided extern and
  // declares the object-file symbol.
  struct ExternAbi {
    u32 name_id = 0;
    std::string raw_name;
    SailCppSig sail_sig;
    std::string native_symbol;
    std::vector<SType> native_params;
    SType native_ret;
    bool native_sret = false; // The LLVM caller supplies result storage.

    bool has_native_symbol() const { return !native_symbol.empty(); }
  };
  std::unordered_map<u32, ExternAbi> externs;
};

} // namespace sail

#endif
