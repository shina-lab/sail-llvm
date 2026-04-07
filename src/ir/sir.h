#ifndef SAIL_IR_SIR_H
#define SAIL_IR_SIR_H

#include <cstdint>
#include <string>
#include <vector>

#include "support/intern.h"

namespace sail {

// Phase 1 SIR: extremely minimal. Phase 3 expands this into a real
// instruction set with basic blocks, phis, switches, etc. For Phase 1
// we only need straight-line statements.

enum class SKind : uint8_t {
  Unit, Bool, FBits, FInt, Str,
};

struct SType {
  SKind k = SKind::Unit;
  uint32_t width = 0;  // FBits/FInt width in bits
};

inline SType st(SKind k, uint32_t w = 0) {
  SType t;
  t.k = k;
  t.width = w;
  return t;
}

using ValueId = uint32_t;
constexpr ValueId kInvalidValue = 0xffffffff;

enum class IKind : uint8_t {
  ConstInt,        // result := constant int
  ConstStr,        // result := constant string ptr (interned text)
  ConstBool,
  ConstUnit,
  Call,            // result := call <fn>(args...)
  Ret,             // ret <val> (or ret void if value is invalid)
};

struct SInstr {
  IKind k;
  SType ty;
  ValueId result = kInvalidValue;
  // Operands
  std::vector<ValueId> args;
  // Payload
  int64_t int_val = 0;
  bool bool_val = false;
  Symbol str_val;        // ConstStr (interned)
  Symbol callee;         // Call
};

struct SFunction {
  Symbol name;
  std::vector<SType> param_tys;
  SType return_ty;
  std::vector<SInstr> instrs;
  uint32_t next_value = 0;

  ValueId fresh() { return next_value++; }
};

struct SModule {
  std::vector<SFunction> functions;
  // External callee declarations the runtime provides.
  // (callee_name, return_ty, param_tys)
  struct Extern {
    Symbol name;
    SType ret;
    std::vector<SType> params;
  };
  std::vector<Extern> externs;
};

}  // namespace sail

#endif
