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
};

} // namespace sail

#endif
