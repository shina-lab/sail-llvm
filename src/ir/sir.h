#ifndef SAIL_IR_SIR_H
#define SAIL_IR_SIR_H

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "support/intern.h"

namespace sail {

// Phase 1 SIR: extremely minimal. Phase 3 expands this into a real
// instruction set with basic blocks, phis, switches, etc. For Phase 1
// we only need straight-line statements.

enum class SKind : uint8_t {
  Unit, Bool, FBits, FInt, Str, Tuple, Vector,
};

struct SType {
  SKind k = SKind::Unit;
  uint32_t width = 0;  // FBits/FInt width in bits, Vector length
  // For Tuple: pointer to a heap-allocated array of element types,
  // owned by the SModule. n_elems is the count.
  // For Vector: elems[0] is the element type; n_elems is unused (use width).
  const SType *elems = nullptr;
  uint32_t n_elems = 0;
  // For Tuple: optional name of the originating Sail struct (Symbol id),
  // 0 if it's an anonymous tuple. Used by Field access to find the
  // field index via the sema StructInfo registry.
  uint32_t struct_name_id = 0;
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
  // Phase 3: arithmetic and control flow
  Add, Sub, Mul, SDiv, SRem, Shl, LShr, AShr,
  And, Or, Xor,
  ICmpEq, ICmpNe, ICmpSLt, ICmpSLe, ICmpSGt, ICmpSGe,
  ICmpULt, ICmpULe, ICmpUGt, ICmpUGe,
  Neg,             // 0 - x
  Not,             // ~x or !x
  // Conversions
  ZExt, SExt, Trunc,
  // Local mutable storage (for Sail `var`).
  Alloca,          // result := alloca <ty>
  Store,           // store <val> -> args[0] (ptr)
  Load,            // result := load <ty> from args[0] (ptr)
  // Control flow
  Br,              // br label %bb<int_val>
  CondBr,          // cond_br args[0], %bb<int_val>, %bb<int_val2>
  Phi,             // phi (val,bb) pairs in args + phi_blocks
  Label,           // basic block label, int_val is block id
  // Tuples (lowered to LLVM literal struct types)
  MakeTuple,       // result := { args[0], args[1], ... }
  TupleField,      // result := extractvalue args[0], int_val
  // Register access (str_val carries the register name as a Symbol).
  RegLoad,         // result := load <ty>, ptr @<reg>
  RegStore,        // store <ty> args[0], ptr @<reg>
  // Vector dynamic access via stack temp + GEP.
  VecAccess,       // result := load(GEP(alloca(args[0]), 0, args[1]))
  // Vector literal: i.args = element values, i.ty = vector SType.
  // Lowered as a chain of insertvalue from undef.
  VecLit,
  // Vector element update: result is a copy of args[0] (the vector)
  // with element args[1] (the index) replaced by args[2]. Lowered
  // via alloca + store + GEP + element store + load.
  VecUpdate,
};

struct SInstr {
  IKind k;
  SType ty;
  ValueId result = kInvalidValue;
  // Operands
  std::vector<ValueId> args;
  // Payload
  int64_t int_val = 0;
  int64_t int_val2 = 0;
  bool bool_val = false;
  Symbol str_val;        // ConstStr (interned)
  Symbol callee;         // Call
  // Phi predecessor block ids paired with args
  std::vector<int64_t> phi_blocks;
};

struct SFunction {
  Symbol name;
  std::vector<SType> param_tys;
  SType return_ty;
  // Entry-block allocas (kept separate so the LLVM emitter can hoist them
  // to the function's entry block where mem2reg expects them).
  std::vector<SInstr> entry_allocas;
  std::vector<SInstr> instrs;
  uint32_t next_value = 0;
  uint32_t next_block = 0;  // basic block id counter

  ValueId fresh() { return next_value++; }
  uint32_t fresh_block() { return next_block++; }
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
  // Global registers — emitted as `@name = global <ty> zeroinitializer`.
  struct Register {
    Symbol name;
    SType ty;
  };
  std::vector<Register> registers;

  // Storage for tuple element type arrays referenced by SType::elems.
  // deque so push_back doesn't invalidate previously-handed-out pointers.
  std::deque<std::vector<SType>> tuple_element_pool;

  SType make_tuple_ty(std::vector<SType> elems) {
    tuple_element_pool.push_back(std::move(elems));
    SType t;
    t.k = SKind::Tuple;
    t.elems = tuple_element_pool.back().data();
    t.n_elems = uint32_t(tuple_element_pool.back().size());
    return t;
  }
};

}  // namespace sail

#endif
