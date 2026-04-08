#include "sema/sema_dump.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>

namespace sail {

namespace {

void format_type(std::string &out, const Type *t) {
  if (!t) {
    out += "<null>";
    return;
  }
  out += type_name(t->kind);
  switch (t->kind) {
  case TypeKind::Bits: {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "(%lld)", (long long)t->width);
    out += buf;
    break;
  }
  case TypeKind::Vector: {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "[%lld]", (long long)t->width);
    out += buf;
    if (t->n_children > 0 && t->children) {
      out += "<";
      format_type(out, t->children[0]);
      out += ">";
    }
    break;
  }
  case TypeKind::List:
    if (t->n_children > 0 && t->children) {
      out += "<";
      format_type(out, t->children[0]);
      out += ">";
    }
    break;
  case TypeKind::Tuple:
    out += "{";
    for (u32 i = 0; i < t->n_children; i++) {
      if (i)
        out += ", ";
      format_type(out, t->children[i]);
    }
    out += "}";
    break;
  case TypeKind::Fn:
    out += "(";
    for (u32 i = 0; i < t->n_children; i++) {
      if (i)
        out += ", ";
      format_type(out, t->children[i]);
    }
    out += ") -> ";
    format_type(out, t->result);
    break;
  case TypeKind::Union: {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "#%u", t->struct_name_id);
    out += buf;
    break;
  }
  default:
    break;
  }
}

// Helper: produce a sorted view of an unordered_map keyed by name id,
// resolved through the interner. Lets us emit deterministic output.
template <typename M>
std::vector<std::pair<std::string, typename M::const_iterator>>
sorted_view(const M &m, const Interner &interner) {
  std::vector<std::pair<std::string, typename M::const_iterator>> v;
  v.reserve(m.size());
  for (auto it = m.begin(); it != m.end(); ++it) {
    v.emplace_back(std::string(interner.str(Symbol{it->first})), it);
  }
  std::sort(v.begin(), v.end(),
            [](const auto &a, const auto &b) { return a.first < b.first; });
  return v;
}

} // namespace

std::string sema_dump(const ElaboratedProgram &prog, const Interner &interner) {
  std::string out;

  out += "; --- globals ---\n";
  for (auto &kv : sorted_view(prog.globals, interner)) {
    out += kv.first;
    out += " : ";
    format_type(out, kv.second->second);
    out += "\n";
  }

  out += "\n; --- structs ---\n";
  for (auto &kv : sorted_view(prog.structs, interner)) {
    const StructInfo &si = kv.second->second;
    out += "struct ";
    out += kv.first;
    out += " {\n";
    for (size_t i = 0; i < si.field_names.size(); i++) {
      out += "  ";
      out += interner.str(si.field_names[i]);
      out += " : ";
      if (i < si.field_types.size())
        format_type(out, si.field_types[i]);
      out += "\n";
    }
    out += "}\n";
  }

  out += "\n; --- unions ---\n";
  for (auto &kv : sorted_view(prog.unions, interner)) {
    const UnionInfo &ui = kv.second->second;
    out += "union ";
    out += kv.first;
    out += " {\n";
    for (const UnionVariantInfo &v : ui.variants) {
      out += "  ";
      out += interner.str(v.name);
      if (!v.payload_types.empty()) {
        out += " : (";
        for (size_t i = 0; i < v.payload_types.size(); i++) {
          if (i)
            out += ", ";
          format_type(out, v.payload_types[i]);
        }
        out += ")";
      }
      out += "\n";
    }
    out += "}\n";
  }

  out += "\n; --- enums ---\n";
  for (auto &kv : sorted_view(prog.enums, interner)) {
    const EnumInfo &ei = kv.second->second;
    out += "enum ";
    out += kv.first;
    out += " { ";
    for (size_t i = 0; i < ei.variants.size(); i++) {
      if (i)
        out += ", ";
      out += interner.str(ei.variants[i]);
    }
    out += " }\n";
  }

  out += "\n; --- registers ---\n";
  for (auto &kv : sorted_view(prog.registers, interner)) {
    out += "register ";
    out += kv.first;
    out += " : ";
    format_type(out, kv.second->second);
    out += "\n";
  }

  out += "\n; --- type aliases ---\n";
  for (auto &kv : sorted_view(prog.type_aliases, interner)) {
    out += "type ";
    out += kv.first;
    out += " = (TypeNode)\n";
  }

  out += "\n; --- overloads ---\n";
  for (auto &kv : sorted_view(prog.overloads, interner)) {
    out += "overload ";
    out += kv.first;
    out += " { ";
    for (size_t i = 0; i < kv.second->second.size(); i++) {
      if (i)
        out += ", ";
      out += interner.str(Symbol{kv.second->second[i]});
    }
    out += " }\n";
  }

  out += "\n; --- bitfields ---\n";
  for (auto &kv : sorted_view(prog.bitfields, interner)) {
    const auto &bi = kv.second->second;
    char wbuf[32];
    std::snprintf(wbuf, sizeof(wbuf), " : bits(%u)", bi.width);
    out += "bitfield ";
    out += kv.first;
    out += wbuf;
    out += " { ";
    bool first = true;
    for (const auto &fr : bi.field_range) {
      if (!first)
        out += ", ";
      first = false;
      out += interner.str(Symbol{fr.first});
      char rbuf[32];
      std::snprintf(rbuf, sizeof(rbuf), "[%d..%d]", fr.second.first,
                    fr.second.second);
      out += rbuf;
    }
    out += " }\n";
  }

  out += "\n; --- let constants ---\n";
  for (auto &kv : sorted_view(prog.let_const_value, interner)) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), " = %lld", (long long)kv.second->second);
    out += "let ";
    out += kv.first;
    out += buf;
    out += "\n";
  }

  out += "\n; --- functions (codegen order) ---\n";
  for (FunDef *fd : prog.functions) {
    if (!fd)
      continue;
    out += interner.str(fd->name);
    out += "/";
    char arity[16];
    std::snprintf(arity, sizeof(arity), "%u", fd->n_params);
    out += arity;
    if (fd->is_clause)
      out += " [clause]";
    out += "\n";
  }

  return out;
}

} // namespace sail
