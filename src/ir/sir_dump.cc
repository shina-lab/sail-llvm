#include "ir/sir_dump.h"

#include <cstdio>
#include <string>

namespace sail {

namespace {

const char *kind_str(IKind k) {
  switch (k) {
  case IKind::ConstInt:
    return "const_int";
  case IKind::ConstStr:
    return "const_str";
  case IKind::ConstBool:
    return "const_bool";
  case IKind::ConstUnit:
    return "const_unit";
  case IKind::Call:
    return "call";
  case IKind::Ret:
    return "ret";
  case IKind::Add:
    return "add";
  case IKind::Sub:
    return "sub";
  case IKind::Mul:
    return "mul";
  case IKind::SDiv:
    return "sdiv";
  case IKind::SRem:
    return "srem";
  case IKind::Shl:
    return "shl";
  case IKind::LShr:
    return "lshr";
  case IKind::AShr:
    return "ashr";
  case IKind::And:
    return "and";
  case IKind::Or:
    return "or";
  case IKind::Xor:
    return "xor";
  case IKind::ICmpEq:
    return "icmp_eq";
  case IKind::ICmpNe:
    return "icmp_ne";
  case IKind::ICmpSLt:
    return "icmp_slt";
  case IKind::ICmpSLe:
    return "icmp_sle";
  case IKind::ICmpSGt:
    return "icmp_sgt";
  case IKind::ICmpSGe:
    return "icmp_sge";
  case IKind::ICmpULt:
    return "icmp_ult";
  case IKind::ICmpULe:
    return "icmp_ule";
  case IKind::ICmpUGt:
    return "icmp_ugt";
  case IKind::ICmpUGe:
    return "icmp_uge";
  case IKind::Neg:
    return "neg";
  case IKind::Not:
    return "not";
  case IKind::ZExt:
    return "zext";
  case IKind::SExt:
    return "sext";
  case IKind::Trunc:
    return "trunc";
  case IKind::Alloca:
    return "alloca";
  case IKind::Store:
    return "store";
  case IKind::Load:
    return "load";
  case IKind::Br:
    return "br";
  case IKind::CondBr:
    return "cond_br";
  case IKind::Phi:
    return "phi";
  case IKind::Label:
    return "label";
  case IKind::MakeTuple:
    return "make_tuple";
  case IKind::TupleField:
    return "tuple_field";
  case IKind::RegLoad:
    return "reg_load";
  case IKind::RegStore:
    return "reg_store";
  case IKind::VecAccess:
    return "vec_access";
  case IKind::VecLit:
    return "vec_lit";
  case IKind::VecUpdate:
    return "vec_update";
  case IKind::UnionMake:
    return "union_make";
  case IKind::UnionTag:
    return "union_tag";
  case IKind::UnionGetField:
    return "union_get_field";
  }
  return "?";
}

void format_ty(std::string &out, const SType &t) {
  switch (t.k) {
  case SKind::Unit:
    out += "unit";
    break;
  case SKind::Bool:
    out += "i1";
    break;
  case SKind::FInt: {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "i%u", t.width ? t.width : 64);
    out += buf;
    break;
  }
  case SKind::FBits: {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "b%u", t.width ? t.width : 64);
    out += buf;
    break;
  }
  case SKind::Str:
    out += "str";
    break;
  case SKind::Tuple:
    out += "{";
    for (u32 i = 0; i < t.n_elems; i++) {
      if (i)
        out += ", ";
      if (t.elems)
        format_ty(out, t.elems[i]);
      else
        out += "?";
    }
    out += "}";
    break;
  case SKind::Vector: {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "vec[%u]", t.width);
    out += buf;
    if (t.n_elems > 0 && t.elems) {
      out += "<";
      format_ty(out, t.elems[0]);
      out += ">";
    }
    break;
  }
  case SKind::Union: {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "union#%u", t.struct_name_id);
    out += buf;
    break;
  }
  case SKind::List:
    out += "list";
    break;
  }
}

// Append a comma-separated rendering of a type span (extern params,
// function param_tys). Caller supplies the surrounding brackets, since
// extern signatures wrap them in `(...)` and the function header does
// the same.
void format_ty_list(std::string &out, const std::vector<SType> &tys) {
  for (size_t i = 0; i < tys.size(); i++) {
    if (i)
      out += ", ";
    format_ty(out, tys[i]);
  }
}

void format_value(std::string &out, ValueId v) {
  if (v == kInvalidValue) {
    out += "_";
    return;
  }
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%%%u", v);
  out += buf;
}

void format_instr(std::string &out, const SInstr &i, const Interner &interner) {
  out += "  ";
  if (i.result != kInvalidValue) {
    format_value(out, i.result);
    out += " = ";
  }
  out += kind_str(i.k);
  out += " ";
  format_ty(out, i.ty);
  // Opcode-specific payload first.
  switch (i.k) {
  case IKind::ConstInt:
  case IKind::Label:
  case IKind::Br: {
    char buf[32];
    std::snprintf(buf, sizeof(buf), " %lld", (long long)i.int_val);
    out += buf;
    break;
  }
  case IKind::ConstBool:
    out += i.bool_val ? " true" : " false";
    break;
  case IKind::ConstStr:
    out += " \"";
    out += interner.str(i.str_val);
    out += "\"";
    break;
  case IKind::Call:
    out += " @";
    out += interner.str(i.callee);
    break;
  case IKind::CondBr: {
    char buf[40];
    std::snprintf(buf, sizeof(buf), " then=%lld else=%lld",
                  (long long)i.int_val, (long long)i.int_val2);
    out += buf;
    break;
  }
  case IKind::TupleField:
  case IKind::UnionGetField: {
    char buf[40];
    std::snprintf(buf, sizeof(buf), " #%lld", (long long)i.int_val);
    if (i.k == IKind::UnionGetField) {
      char buf2[16];
      std::snprintf(buf2, sizeof(buf2), ".%lld", (long long)i.int_val2);
      out += buf;
      out += buf2;
    } else {
      out += buf;
    }
    break;
  }
  case IKind::UnionMake: {
    char buf[24];
    std::snprintf(buf, sizeof(buf), " tag=%lld", (long long)i.int_val);
    out += buf;
    break;
  }
  case IKind::RegLoad:
  case IKind::RegStore:
    out += " @";
    out += interner.str(i.str_val);
    break;
  default:
    break;
  }
  if (!i.args.empty()) {
    out += " (";
    for (size_t a = 0; a < i.args.size(); a++) {
      if (a)
        out += ", ";
      format_value(out, i.args[a]);
    }
    out += ")";
  }
  out += "\n";
}

} // namespace

std::string sir_dump(const SModule &m, const Interner &interner) {
  std::string out;
  out += "; --- externs ---\n";
  for (const auto &e : m.externs) {
    out += "extern @";
    out += interner.str(e.name);
    out += " : (";
    format_ty_list(out, e.params);
    out += ") -> ";
    format_ty(out, e.ret);
    out += "\n";
  }
  out += "\n; --- registers ---\n";
  for (const auto &r : m.registers) {
    out += "register @";
    out += interner.str(r.name);
    out += " : ";
    format_ty(out, r.ty);
    out += "\n";
  }
  out += "\n; --- functions ---\n";
  for (const SFunction &f : m.functions) {
    out += "function @";
    out += interner.str(f.name);
    out += "(";
    format_ty_list(out, f.param_tys);
    out += ") -> ";
    format_ty(out, f.return_ty);
    out += " {\n";
    for (const SInstr &i : f.entry_allocas)
      format_instr(out, i, interner);
    for (const SInstr &i : f.instrs)
      format_instr(out, i, interner);
    out += "}\n\n";
  }
  return out;
}

} // namespace sail
