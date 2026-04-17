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

  struct EnumVariantInfo {
    Symbol name;
    i64 tag = 0;
  };
  std::unordered_map<u32, std::vector<EnumVariantInfo>> enum_info;

  std::unordered_map<u32, std::vector<Symbol>> union_variant_names;
  std::unordered_map<u32, u64> union_payload_size;

  // OCaml Sail C++ type classification for a single value (param or
  // return). Used by the wrapper emitter to generate method
  // declarations that match the OCaml Sail C++ convention.
  enum class SailCppKind : u8 {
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

  // Per-val-declaration OCaml Sail C++ type signature for functions
  // whose body is NOT in the Sail source (user externs). Keyed by
  // function name id.
  struct SailCppSig {
    SailCppKind ret = SailCppKind::Other;
    u32 ret_name_id = 0;
    SType ret_sir_type;
    std::vector<SailCppKind> params;
    std::vector<u32> param_name_ids;
    std::vector<SType> param_sir_types;
  };
  std::unordered_map<u32, SailCppSig> val_cpp_sigs;

  // User-provided extern declarations discovered during LLVM lowering.
  struct UserExtern {
    std::string symbol;
    std::string raw_name;
    u32 name_id = 0;
    std::vector<SType> params;
    SType ret;
  };
  std::vector<UserExtern> user_externs;
};

} // namespace sail

#endif
