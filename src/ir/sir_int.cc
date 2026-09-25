#include "ir/sir_int.h"

#include <optional>
#include <unordered_map>

namespace sail {
namespace {

struct Division {
  IKind op;
  bool euclidean = false;
};

std::optional<Division> division_builtin(const SInstr &i,
                                        const Interner &interner) {
  if (i.k != IKind::Call || i.args.size() != 2)
    return std::nullopt;
  std::string_view name = interner.str(i.callee);
  if (name == "tdiv_int" || name == "quot_round_zero" ||
      name == "quot_positive_round_zero")
    return Division{IKind::SDiv};
  if (name == "tmod_int" || name == "rem_round_zero" ||
      name == "rem_positive_round_zero")
    return Division{IKind::SRem};
  if (name == "ediv_int")
    return Division{IKind::SDiv, true};
  if (name == "emod_int")
    return Division{IKind::SRem, true};
  return std::nullopt;
}

IKind unsigned_op(IKind k) {
  switch (k) {
  case IKind::SDiv: return IKind::UDiv;
  case IKind::SRem: return IKind::URem;
  case IKind::ICmpSLt: return IKind::ICmpULt;
  case IKind::ICmpSLe: return IKind::ICmpULe;
  case IKind::ICmpSGt: return IKind::ICmpUGt;
  case IKind::ICmpSGe: return IKind::ICmpUGe;
  default: return k;
  }
}

// A nonnegative mathematical integer may use all 128 representation bits:
// unsigned(bits(128)) is a zero extension even when its LLVM cast is a no-op.
// Prove this property in SIR, where that distinction is still available.
//
// Storage facts follow control-flow edges, including loop backedges. Starting
// at true and removing unsupported facts computes the greatest fixed point,
// so a loop carrying an unsigned value through division retains its domain.
// Each load sees only stores that can reach it; a later signed assignment
// must not change an earlier unsigned load. Escaping storage is unknown.
// This applies equally to if, match, try, and mutable locals, without asking
// the AST lowering sites to reconstruct or manually merge integer facts.
class Nonnegative {
public:
  Nonnegative(const SFunction &fn, const Interner &interner,
              const std::unordered_map<u32, bool> &returns)
      : interner_(interner), returns_(returns), types_(fn.next_value),
        defs_(fn.next_value), slots_(fn.next_value, kInvalidValue),
        escaped_(fn.next_value), facts_(fn.next_value, true) {
    for (u32 v = 0; v < fn.param_tys.size(); ++v) {
      types_[v] = fn.param_tys[v];
      facts_[v] = false;
    }
    u32 slot_count = 0;
    for (const auto &i : fn.entry_allocas) {
      types_[i.result] = i.ty;
      facts_[i.result] = false; // the SSA value is an address
      if (i.ty.k == SKind::FInt)
        slots_[i.result] = slot_count++;
    }
    for (const auto &i : fn.instrs) {
      if (i.result != kInvalidValue) {
        types_[i.result] = i.ty;
        defs_[i.result] = &i;
      }
      for (size_t a = 0; a < i.args.size(); ++a) {
        ValueId v = i.args[a];
        if (v != kInvalidValue && slots_[v] != kInvalidValue &&
            !(a == 0 && (i.k == IKind::Load || i.k == IKind::Store)))
          escaped_[v] = true;
      }
    }
    std::vector<std::vector<bool>> incoming(
        fn.next_block, std::vector<bool>(slot_count, true));
    bool changed;
    do {
      changed = false;
      // An uninitialized slot imposes no value constraint, like an undef
      // input to a phi after mem2reg. In particular, match lowering leaves
      // an unstored fallthrough edge even for exhaustive source patterns.
      std::vector<bool> storage(slot_count, true);
      auto merge_into = [&](u32 block) {
        for (u32 slot = 0; slot < slot_count; ++slot) {
          if (incoming[block][slot] && !storage[slot]) {
            incoming[block][slot] = false;
            changed = true;
          }
        }
      };
      bool terminated = false;
      for (const auto &i : fn.instrs) {
        if (i.k == IKind::Label) {
          if (!terminated)
            merge_into(u32(i.int_val));
          storage = incoming[u32(i.int_val)];
          terminated = false;
          continue;
        }
        if (terminated)
          continue;
        if (i.k == IKind::Store && slots_[i.args[0]] != kInvalidValue)
          storage[slots_[i.args[0]]] = has(i.args[1]);
        ValueId v = i.result;
        if (v != kInvalidValue && facts_[v]) {
          bool nonnegative;
          if (i.k == IKind::Load) {
            ValueId addr = i.args[0];
            nonnegative = slots_[addr] != kInvalidValue && !escaped_[addr] &&
                          storage[slots_[addr]];
          } else {
            nonnegative = prove(v);
          }
          if (!nonnegative) {
            facts_[v] = false;
            changed = true;
          }
        }
        if (i.k == IKind::Br || i.k == IKind::CondBr)
          merge_into(u32(i.int_val));
        if (i.k == IKind::CondBr)
          merge_into(u32(i.int_val2));
        terminated = i.k == IKind::Ret || i.k == IKind::Br ||
                     i.k == IKind::CondBr;
      }
    } while (changed);
  }

  bool has(ValueId v) const {
    return v != kInvalidValue && v < facts_.size() && facts_[v];
  }

  u8 unsigned_args(const SInstr &i) const {
    if (i.args.size() != 2 || i.args[0] == kInvalidValue ||
        i.args[1] == kInvalidValue || types_[i.args[0]].k != SKind::FInt ||
        types_[i.args[1]].k != SKind::FInt)
      return 0;
    return u8(has(i.args[0])) | (u8(has(i.args[1])) << 1);
  }

private:
  const Interner &interner_;
  const std::unordered_map<u32, bool> &returns_;
  std::vector<SType> types_;
  std::vector<const SInstr *> defs_;
  std::vector<u32> slots_;
  std::vector<bool> escaped_, facts_;

  bool prove(ValueId v) const {
    SType ty = types_[v];
    if (ty.k != SKind::FInt)
      return false;
    const SInstr *i = defs_[v];
    if (!i)
      return false;
    auto division = division_builtin(*i, interner_);
    IKind k = division ? division->op : i->k;
    switch (k) {
    case IKind::ConstInt:
      return i->int_val >= 0 &&
             (ty.width >= kSailIntWidth ||
              (static_cast<unsigned __int128>(i->int_val) >>
               ((ty.width ? ty.width : 64) - 1)) == 0);
    case IKind::ZExt: {
      SType src = types_[i->args[0]];
      u32 sw = src.k == SKind::Bool ? 1 : src.width;
      return sw < ty.width ||
             (sw == ty.width &&
              (src.k == SKind::FBits || has(i->args[0])));
    }
    case IKind::SExt:
      return types_[i->args[0]].k == SKind::FInt &&
             types_[i->args[0]].width <= ty.width && has(i->args[0]);
    case IKind::UDiv:
    case IKind::URem:
      return true;
    case IKind::SDiv:
      return has(i->args[0]) && has(i->args[1]);
    case IKind::SRem:
      return (division && division->euclidean) || has(i->args[0]);
    case IKind::Call: {
      // pow2 is nonnegative throughout the supported integer range.
      if (interner_.str(i->callee) == "pow2")
        return true;
      auto it = returns_.find(i->callee.id);
      return it != returns_.end() && it->second;
    }
    default:
      return false;
    }
  }
};

} // namespace

void lower_integer_ops(SModule &module, const Interner &interner) {
  // Return facts are independent of caller assumptions: int parameters keep
  // their signed ABI. This also preserves views returned by bits->int helpers.
  std::unordered_map<u32, bool> returns;
  for (const auto &fn : module.functions)
    returns[fn.name.id] = fn.return_ty.k == SKind::FInt;
  bool changed;
  do {
    changed = false;
    for (const auto &fn : module.functions) {
      if (!returns[fn.name.id])
        continue;
      Nonnegative facts(fn, interner, returns);
      for (const auto &i : fn.instrs) {
        if (i.k == IKind::Ret &&
            (i.args.empty() || !facts.has(i.args[0]))) {
          returns[fn.name.id] = false;
          changed = true;
          break;
        }
      }
    }
  } while (changed);

  for (auto &fn : module.functions) {
    Nonnegative facts(fn, interner, returns);
    for (auto &i : fn.instrs) {
      // Widen an integer view without interpreting its old top bit as a sign.
      if (i.k == IKind::SExt && i.ty.k == SKind::FInt && facts.has(i.args[0]))
        i.k = IKind::ZExt;
      u8 args = facts.unsigned_args(i);
      if (!args)
        continue;
      if (auto division = division_builtin(i, interner)) {
        i.k = division->op;
        i.euclidean_division = division->euclidean;
        i.zero_divisor_returns_zero = true;
      }
      if (i.k == IKind::SDiv || i.k == IKind::SRem ||
          i.k == IKind::ICmpEq || i.k == IKind::ICmpNe ||
          unsigned_op(i.k) != i.k) {
        if (args == 3)
          i.k = unsigned_op(i.k);
        else
          i.unsigned_args = args;
      }
    }
  }
}

} // namespace sail
