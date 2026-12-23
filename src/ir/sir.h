#ifndef SAIL_IR_SIR_H
#define SAIL_IR_SIR_H

#include <cstdint>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "support/intern.h"
#include "support/source_manager.h"

namespace sail {

// Phase 1 SIR: extremely minimal. Phase 3 expands this into a real
// instruction set with basic blocks, phis, switches, etc. For Phase 1
// we only need straight-line statements.

// The LLVM integer width used for Sail's mathematical `int` type.
constexpr u32 kSailIntWidth = 128;

enum class SKind : u8 {
  Unit,
  Bool,
  FBits,
  LBits, // variable-width bitvector (polymorphic bits('n))
  FInt,
  Str,
  Tuple,
  Vector,
  Union,
  List,
};

// True for the numeric SKind values that lower to LLVM integer types.
inline bool is_int_like(SKind k) {
  return k == SKind::FInt || k == SKind::FBits || k == SKind::Bool;
}

struct SType {
  SKind k = SKind::Unit;
  u32 width = 0; // FBits/FInt width in bits, Vector length
  // For Tuple: pointer to a heap-allocated array of element types,
  // owned by the SModule. n_elems is the count.
  // For Vector and List: elems[0] is the element type when known.
  const SType *elems = nullptr;
  u32 n_elems = 0;
  // For Tuple: optional name of the originating Sail struct (Symbol id),
  // 0 if it's an anonymous tuple. Used by Field access to find the
  // field index via the sema StructInfo registry.
  // For Union: name id of the originating Sail union — used to look up
  // the per-variant payload layout in SModule::union_info.
  // For FInt: originating enum name id for C++ fields, 0 for plain int.
  u32 struct_name_id = 0;
};

inline SType st(SKind k, u32 w = 0) {
  SType t;
  t.k = k;
  t.width = w;
  return t;
}

using ValueId = u32;
constexpr ValueId kInvalidValue = 0xffffffff;

enum class IKind : u8 {
  ConstInt, // result := constant int
  ConstStr, // result := constant string ptr (interned text)
  ConstBool,
  ConstUnit,
  Call, // result := call <fn>(args...)
  Ret,  // ret <val> (or ret void if value is invalid)
  // Phase 3: arithmetic and control flow
  Add,
  Sub,
  Mul,
  SDiv,
  SRem,
  UDiv,
  URem,
  Shl,
  LShr,
  AShr,
  And,
  Or,
  Xor,
  ICmpEq,
  ICmpNe,
  ICmpSLt,
  ICmpSLe,
  ICmpSGt,
  ICmpSGe,
  ICmpULt,
  ICmpULe,
  ICmpUGt,
  ICmpUGe,
  Neg, // 0 - x
  Not, // ~x or !x
  // Conversions
  ZExt,
  SExt,
  Trunc,
  // Local mutable storage (for Sail `var`).
  Alloca, // result := alloca <ty>
  Store,  // store <val> -> args[0] (ptr)
  Load,   // result := load <ty> from args[0] (ptr)
  // Control flow
  Br,     // br label %bb<int_val>
  CondBr, // cond_br args[0], %bb<int_val>, %bb<int_val2>
  Label,  // basic block label, int_val is block id
  // Tuples (lowered to LLVM literal struct types)
  MakeTuple,  // result := { args[0], args[1], ... }
  TupleField, // result := extractvalue args[0], int_val
  // Register access (str_val carries the register name as a Symbol).
  RegLoad,  // result := load <ty>, ptr @<reg>
  RegStore, // store <ty> args[0], ptr @<reg>
  ListCons, // prepend args[0] to args[1]
  ListHead, // read the element of type ty from args[0]
  // Vector dynamic access via stack temp + GEP.
  VecAccess, // result := load(GEP(alloca(args[0]), 0, args[1]))
  // Vector literal: i.args = element values, i.ty = vector SType.
  // Lowered as a chain of insertvalue from undef.
  VecLit,
  // Vector element update: result is a copy of args[0] (the vector)
  // with element args[1] (the index) replaced by args[2]. Lowered
  // via alloca + store + GEP + element store + load.
  VecUpdate,
  // Tagged union construction. int_val is the variant tag; ty is the
  // owning union SType (SKind::Union, struct_name_id = union name);
  // args carry the variant's payload field values in declaration
  // order. Each variant's payload field types are looked up in the
  // SModule::union_info registry under ty.struct_name_id.
  UnionMake,
  // Read the i64 tag out of a union value. args[0] = union value;
  // ty is FInt(64).
  UnionTag,
  // Extract a single payload field from a union value. int_val is
  // the variant tag (i.e. which variant's layout to read at), int_val2
  // is the field index within that variant's payload tuple, and
  // args[0] is the union value. ty is the field's SIR type, looked up
  // in SModule::union_info at int_val/int_val2.
  UnionGetField,
};

struct SInstr {
  IKind k;
  SType ty;
  ValueId result = kInvalidValue;
  // Operands
  std::vector<ValueId> args;
  // Payload
  __int128 int_val = 0;
  __int128 int_val2 = 0;
  bool bool_val = false;
  Symbol str_val; // ConstStr (interned)
  Symbol callee;  // Call
  // Mixed-domain integer division and comparison: bit n means operand n
  // is a nonnegative integer view, whose top representation bit is not a
  // sign bit. Both-unsigned operations use UDiv/URem/ICmpU* directly.
  u8 unsigned_args = 0;
  // Named integer division builtins retain the runtime's zero-divisor result.
  bool zero_divisor_returns_zero = false;
  // Euclidean division adjusts the quotient to leave a nonnegative remainder.
  bool euclidean_division = false;
  // Source location of the originating Sail expression. Used by codegen
  // to attach DWARF !dbg metadata to the resulting llvm::Instruction.
  // Default-constructed SourceLoc has file()==0 — codegen treats that
  // as "no debug info for this instruction" and skips setDebugLoc.
  SourceLoc loc;
};

struct SFunction {
  Symbol name;
  std::vector<SType> param_tys;
  SType return_ty;
  // Entry-block allocas (kept separate so the LLVM emitter can hoist them
  // to the function's entry block where mem2reg expects them).
  std::vector<SInstr> entry_allocas;
  std::vector<SInstr> instrs;
  u32 next_value = 0;
  u32 next_block = 0; // basic block id counter

  ValueId fresh() { return next_value++; }
  u32 fresh_block() { return next_block++; }
};

// LLVM-computed byte layout of the per-instance %ModelState struct.
// Populated by codegen/lower.cc::build_state_type immediately after
// it constructs the LLVM struct type, so the wrapper-emit pass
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
    t.n_elems = u32(tuple_element_pool.back().size());
    return t;
  }

  // Build a fixed-length SKind::Vector whose element type is `elem`.
  // The element type is parked in the same tuple_element_pool as the
  // tuple type bridge so the pointer remains stable.
  SType make_vector_ty(SType elem, u32 length) {
    tuple_element_pool.push_back({elem});
    SType t;
    t.k = SKind::Vector;
    t.width = length;
    t.elems = tuple_element_pool.back().data();
    t.n_elems = 1;
    return t;
  }

  SType make_list_ty(SType elem) {
    tuple_element_pool.push_back({elem});
    SType t = st(SKind::List);
    t.elems = tuple_element_pool.back().data();
    t.n_elems = 1;
    return t;
  }

  // Per-variant payload type info for tagged unions. Keyed by union
  // name id (matches SType::struct_name_id when k == Union). The
  // outer vector is indexed by variant tag; the inner vector lists
  // each variant's payload field SIR types in declaration order.
  // Populated by the SIR builder the first time it lowers a union
  // type, and consumed by codegen to compute the storage size and
  // bitcast targets for UnionMake / UnionGetField.
  std::unordered_map<u32, std::vector<std::vector<SType>>> union_info;

  SType make_union_ty(u32 union_name_id) {
    SType t;
    t.k = SKind::Union;
    t.struct_name_id = union_name_id;
    return t;
  }
};

} // namespace sail

#endif
