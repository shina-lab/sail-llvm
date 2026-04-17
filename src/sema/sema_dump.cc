#include "sema/sema_dump.h"

#include <algorithm>
#include <format>
#include <string>

namespace sail {

namespace {

const char *type_name(TypeKind k) {
  switch (k) {
  case TypeKind::Unit:
    return "unit";
  case TypeKind::Bool:
    return "bool";
  case TypeKind::Int:
    return "int";
  case TypeKind::String:
    return "string";
  case TypeKind::Bits:
    return "bits";
  case TypeKind::Tuple:
    return "tuple";
  case TypeKind::Fn:
    return "fn";
  case TypeKind::Vector:
    return "vector";
  case TypeKind::Union:
    return "union";
  case TypeKind::List:
    return "list";
  case TypeKind::Implicit:
    return "implicit";
  case TypeKind::Unknown:
    return "?";
  case TypeKind::Error:
    return "<error>";
  }
  return "?";
}

void format_type(std::string &out, const Type *t) {
  if (!t) {
    out += "<null>";
    return;
  }
  out += type_name(t->kind);
  switch (t->kind) {
  case TypeKind::Bits:
    out += std::format("({})", t->width);
    break;
  case TypeKind::Vector:
    out += std::format("[{}]", t->width);
    if (t->n_children > 0 && t->children) {
      out += "<";
      format_type(out, t->children[0]);
      out += ">";
    }
    break;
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
  case TypeKind::Union:
    out += std::format("#{}", t->struct_name_id);
    break;
  default:
    break;
  }
}

// Helper: produce a sorted view of an unordered_map keyed by name id,
// resolved through the interner. Each entry is (interned name, pointer
// to the mapped value) — the pointer-to-value form lets callers spell
// the value side as `*kv.second` instead of the awkward `kv.second->second`
// you'd get if we stored map iterators here.
template <typename M>
std::vector<std::pair<std::string, const typename M::mapped_type *>>
sorted_view(const M &m, const Interner &interner) {
  std::vector<std::pair<std::string, const typename M::mapped_type *>> v;
  v.reserve(m.size());
  for (const auto &kv : m)
    v.emplace_back(std::string(interner.str(Symbol{kv.first})), &kv.second);
  std::sort(v.begin(), v.end(),
            [](const auto &a, const auto &b) { return a.first < b.first; });
  return v;
}

// Dump a "<header>" section followed by one "<kw> name : type\n" line
// per entry of `m`, sorted by interned name. The leading keyword is
// elided when empty (used for the bare-name globals section). Shared
// by the globals and registers sections, which are otherwise spelled
// the same way.
template <typename M>
void dump_typed_section(std::string &out, const char *header, const char *kw,
                        const M &m, const Interner &interner) {
  out += header;
  for (auto &kv : sorted_view(m, interner)) {
    if (kw[0]) {
      out += kw;
      out += " ";
    }
    out += kv.first;
    out += " : ";
    format_type(out, *kv.second);
    out += "\n";
  }
}

} // namespace

std::string sema_dump(const ElaboratedProgram &prog, const Interner &interner) {
  std::string out;

  dump_typed_section(out, "; --- globals ---\n", "", prog.facts.globals, interner);

  out += "\n; --- structs ---\n";
  for (auto &kv : sorted_view(prog.structs, interner)) {
    const StructInfo &si = *kv.second;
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
    const UnionInfo &ui = *kv.second;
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
    const EnumInfo &ei = *kv.second;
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

  dump_typed_section(out, "\n; --- registers ---\n", "register", prog.facts.registers,
                     interner);

  out += "\n; --- type aliases ---\n";
  for (auto &kv : sorted_view(prog.facts.type_aliases, interner)) {
    out += "type ";
    out += kv.first;
    out += " = (TypeNode)\n";
  }

  out += "\n; --- overloads ---\n";
  for (auto &kv : sorted_view(prog.facts.overloads, interner)) {
    out += "overload ";
    out += kv.first;
    out += " { ";
    const auto &alts = *kv.second;
    for (size_t i = 0; i < alts.size(); i++) {
      if (i)
        out += ", ";
      out += interner.str(Symbol{alts[i]});
    }
    out += " }\n";
  }

  out += "\n; --- bitfields ---\n";
  for (auto &kv : sorted_view(prog.facts.bitfields, interner)) {
    const auto &bi = *kv.second;
    out += "bitfield ";
    out += kv.first;
    out += std::format(" : bits({})", bi.width);
    out += " { ";
    bool first = true;
    for (const auto &fr : bi.field_range) {
      if (!first)
        out += ", ";
      first = false;
      out += interner.str(Symbol{fr.first});
      out += std::format("[{}..{}]", fr.second.first, fr.second.second);
    }
    out += " }\n";
  }

  out += "\n; --- let constants ---\n";
  for (auto &kv : sorted_view(prog.facts.let_const_value, interner)) {
    out += "let ";
    out += kv.first;
    out += std::format(" = {}\n", *kv.second);
  }

  out += "\n; --- functions (codegen order) ---\n";
  for (FunDef *fd : prog.functions) {
    if (!fd)
      continue;
    out += interner.str(fd->name);
    out += std::format("/{}", fd->n_params);
    if (fd->is_clause)
      out += " [clause]";
    out += "\n";
  }

  return out;
}

} // namespace sail
