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

enum class SKind : u8 {
  Unit,
  Bool,
  FBits,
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
  // For Vector: elems[0] is the element type; n_elems is unused (use width).
  const SType *elems = nullptr;
  u32 n_elems = 0;
  // For Tuple: optional name of the originating Sail struct (Symbol id),
  // 0 if it's an anonymous tuple. Used by Field access to find the
  // field index via the sema StructInfo registry.
  // For Union: name id of the originating Sail union — used to look up
  // the per-variant payload layout in SModule::union_info.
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
  i64 int_val = 0;
  i64 int_val2 = 0;
  bool bool_val = false;
  Symbol str_val; // ConstStr (interned)
  Symbol callee;  // Call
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
// downstream (codegen/cpp_emit.cc) can stamp matching
// `static_assert(offsetof(...) == N)` and
// `static_assert(sizeof(...) == M)` lines into the generated header.
// Catches any drift between sailc's internal layout and the C++
// side's reconstruction at C++ compile time, before runtime memory
// corruption can take hold.
struct StateLayout {
  // One byte offset per entry in `SModule::registers`, in the same
  // index order. Empty when build_state_type hasn't run yet (e.g.
  // when the driver short-circuits before codegen).
  std::vector<u64> field_offsets;
  // Per-field alloc sizes (in bytes) parallel to `field_offsets`.
  // Used by the wrapper-emit pass as a byte-array fallback for any
  // register type the simple C++ type mapper can't render: instead
  // of guessing `int64_t` (which drifts), emit
  // `alignas(N) uint8_t name[sz]` where sz is the LLVM value.
  std::vector<u64> field_sizes;
  // Per-field alignment (in bytes), parallel to the others.
  std::vector<u64> field_aligns;
  // Total alloc size of the LLVM struct (matches the value
  // __sail_state_size() returns at runtime).
  u64 size = 0;
};

struct SModule {
  std::vector<SFunction> functions;
  // Filled in by codegen/lower.cc; consumed by codegen/cpp_emit.cc.
  // See StateLayout's docstring for the contract.
  StateLayout state_layout;

  // OCaml Sail C++ type classification for a single value (param or
  // return). Used by the wrapper emitter to generate method
  // declarations that match the OCaml Sail C++ convention.
  enum class SailCppKind : u8 {
    SailInt, // Sail `int` → C++ `sail_int` (pointer-passing)
    Lbits,   // Sail `bits('n)` (polymorphic) or bits(>64) → `lbits`
    Fbits,   // Sail `bits(N≤64)` → `uint64_t`
    Bool,    // → `bool`
    Unit,    // → `unit`
    Str,     // → `sail_string`
    Struct,  // named struct
    Enum,    // named enum
    Union,   // tagged union
    Other,   // everything else
  };

  // Per-val-declaration OCaml Sail C++ type signature for functions
  // whose body is NOT in the Sail source (user externs). Keyed by
  // function name id. Populated by sir_build from `prog_.globals`
  // for every `val` declaration that's not in `prog_.functions`.
  // The wrapper emitter consults this to determine the exact OCaml
  // Sail method signature (sail_int for ints, lbits for polymorphic
  // bits, out-pointer for wide/polymorphic returns).
  struct SailCppSig {
    SailCppKind ret = SailCppKind::Other;
    u32 ret_name_id = 0; // For Union/Struct/Enum returns: the type name id
    SType ret_sir_type;  // SIR-lowered return type (for tuple name computation)
    std::vector<SailCppKind> params;
    std::vector<u32> param_name_ids; // parallel; 0 for non-named types
    // SIR-lowered parameter types from the val declaration. Used by
    // lazy_declare_callee to declare user externs with the correct
    // types (the val declaration is authoritative; call-site types
    // may be wider due to polymorphism).
    std::vector<SType> param_sir_types;
  };
  std::unordered_map<u32, SailCppSig> val_cpp_sigs;

  // When true, the LLVM lowering pass prepends a ModelState*
  // parameter to every user-provided extern (the lazy-declared
  // callees from `val` declarations whose body lives outside
  // the project). Set by the driver before emit_llvm when
  // --emit-cpp-wrapper is active; the wrapper-emit pass then
  // provides reverse trampolines that downcast the state pointer
  // back to the class and call the user-defined member method.
  // When false (the default, used for --emit-obj and standalone
  // binaries), user externs stay stateless so they can be linked
  // against plain C implementations.
  bool user_externs_take_state = false;

  // User-provided extern declarations discovered during LLVM
  // lowering (by lazy_declare_callee). Populated only when
  // user_externs_take_state is true. Each entry records the
  // sailc-mangled .o symbol name, the SIR parameter types (NOT
  // including the state pointer), and the return type. The
  // wrapper-emit pass reads this to emit class method
  // declarations and reverse trampolines.
  struct UserExtern {
    std::string symbol;   // sailc_mangle(name)
    std::string raw_name; // interned Sail source name
    u32 name_id = 0;      // Symbol id for val_cpp_sigs lookup
    std::vector<SType> params;
    SType ret;
    bool lbits_ret = false; // true if val spec classifies return as Lbits
                            // (polymorphic bitvector); needs sret
  };
  std::vector<UserExtern> user_externs;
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

  // Per-variant payload type info for tagged unions. Keyed by union
  // name id (matches SType::struct_name_id when k == Union). The
  // outer vector is indexed by variant tag; the inner vector lists
  // each variant's payload field SIR types in declaration order.
  // Populated by the SIR builder the first time it lowers a union
  // type, and consumed by codegen to compute the storage size and
  // bitcast targets for UnionMake / UnionGetField.
  std::unordered_map<u32, std::vector<std::vector<SType>>> union_info;
  // Union IDs created from `newtype` (transparent single-variant wrappers).
  std::unordered_set<u32> newtype_union_ids;

  // Per-struct field info for Sail record types. Keyed by struct
  // name id (matches SType::struct_name_id when k == Tuple and the
  // tuple originated from a named Sail `struct X = { ... }`). Each
  // entry lists the struct's fields in declaration order — name
  // and SIR type. Populated by the SIR builder when lowering a
  // type that references the struct, consumed by the wrapper-emit
  // pass (codegen/cpp_emit.cc) to declare matching C++ structs in
  // the generated header.
  struct StructFieldInfo {
    Symbol name;
    SType type;
  };
  std::unordered_map<u32, std::vector<StructFieldInfo>> struct_info;

  // Sail enum types. Keyed by enum name id; the value is the
  // ordered variant list (name + integer tag). The wrapper pass
  // emits a matching C++ `enum` declaration with these tag
  // constants, so user code that already targets OCaml Sail's
  // header (which uses the same names) keeps compiling against
  // the sailc-built wrapper.
  struct EnumVariantInfo {
    Symbol name;
    i64 tag = 0;
  };
  std::unordered_map<u32, std::vector<EnumVariantInfo>> enum_info;

  // Per-union variant naming. Parallel to `union_info`'s payload
  // type vectors: index N of `union_variant_names[union_id]` is
  // the variant at tag N. The wrapper pass uses this to emit
  // named variant fields inside the C++ tagged-union type so
  // hand-written extern code can write
  // `rop->variants.zSomezIbzK = ...` exactly the way it would
  // against the OCaml Sail backend.
  std::unordered_map<u32, std::vector<Symbol>> union_variant_names;

  // Per-union LLVM-computed payload byte size. Stamped by
  // codegen/lower.cc::union_storage_type so the wrapper pass can
  // size the C++ tagged-union storage byte-for-byte the same way.
  std::unordered_map<u32, u64> union_payload_size;

  SType make_union_ty(u32 union_name_id) {
    SType t;
    t.k = SKind::Union;
    t.struct_name_id = union_name_id;
    return t;
  }
};

} // namespace sail

#endif
