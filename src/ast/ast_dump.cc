#include "ast/ast_dump.h"

#include <cstdio>
#include <string>

namespace sail {

namespace {

const char *expr_kind_str(ExprKind k) {
  switch (k) {
  case ExprKind::IntLit:
    return "IntLit";
  case ExprKind::StringLit:
    return "StringLit";
  case ExprKind::BoolLit:
    return "BoolLit";
  case ExprKind::BitsLit:
    return "BitsLit";
  case ExprKind::UnitLit:
    return "UnitLit";
  case ExprKind::Var:
    return "Var";
  case ExprKind::Call:
    return "Call";
  case ExprKind::Block:
    return "Block";
  case ExprKind::Let:
    return "Let";
  case ExprKind::If:
    return "If";
  case ExprKind::Tuple:
    return "Tuple";
  case ExprKind::Assign:
    return "Assign";
  case ExprKind::Return:
    return "Return";
  case ExprKind::Throw:
    return "Throw";
  case ExprKind::Try:
    return "Try";
  case ExprKind::Match:
    return "Match";
  case ExprKind::StructLit:
    return "StructLit";
  case ExprKind::StructUpdate:
    return "StructUpdate";
  case ExprKind::Field:
    return "Field";
  case ExprKind::Index:
    return "Index";
  case ExprKind::Cast:
    return "Cast";
  case ExprKind::Foreach:
    return "Foreach";
  case ExprKind::While:
    return "While";
  case ExprKind::Repeat:
    return "Repeat";
  case ExprKind::Vector:
    return "Vector";
  case ExprKind::List:
    return "List";
  case ExprKind::Cons:
    return "Cons";
  case ExprKind::Ref:
    return "Ref";
  case ExprKind::Deref:
    return "Deref";
  case ExprKind::Sizeof:
    return "Sizeof";
  }
  return "?";
}

const char *pat_kind_str(PatKind k) {
  switch (k) {
  case PatKind::Wildcard:
    return "Wildcard";
  case PatKind::Var:
    return "Var";
  case PatKind::IntLit:
    return "IntLit";
  case PatKind::StringLit:
    return "StringLit";
  case PatKind::BoolLit:
    return "BoolLit";
  case PatKind::BitsLit:
    return "BitsLit";
  case PatKind::Tuple:
    return "Tuple";
  case PatKind::Cons:
    return "Cons";
  case PatKind::Constructor:
    return "Constructor";
  case PatKind::Struct:
    return "Struct";
  case PatKind::As:
    return "As";
  case PatKind::Typed:
    return "Typed";
  case PatKind::BitsConcat:
    return "BitsConcat";
  }
  return "?";
}

const char *type_node_kind_str(TypeNodeKind k) {
  switch (k) {
  case TypeNodeKind::Unit:
    return "Unit";
  case TypeNodeKind::Bool:
    return "Bool";
  case TypeNodeKind::Int:
    return "Int";
  case TypeNodeKind::String:
    return "String";
  case TypeNodeKind::Bits:
    return "Bits";
  case TypeNodeKind::Bit:
    return "Bit";
  case TypeNodeKind::Named:
    return "Named";
  case TypeNodeKind::Tuple:
    return "Tuple";
  case TypeNodeKind::Fn:
    return "Fn";
  case TypeNodeKind::App:
    return "App";
  case TypeNodeKind::Range:
    return "Range";
  case TypeNodeKind::Set:
    return "Set";
  case TypeNodeKind::IntLit:
    return "IntLit";
  case TypeNodeKind::Vector:
    return "Vector";
  case TypeNodeKind::FVector:
    return "FVector";
  case TypeNodeKind::List:
    return "List";
  case TypeNodeKind::Atom:
    return "Atom";
  case TypeNodeKind::Real:
    return "Real";
  case TypeNodeKind::Var:
    return "Var";
  case TypeNodeKind::Implicit:
    return "Implicit";
  }
  return "?";
}

struct Dumper {
  std::string out;
  const Interner &interner;
  int indent_ = 0;

  Dumper(const Interner &i) : interner(i) {}

  void indent() {
    for (int i = 0; i < indent_; i++)
      out += "  ";
  }

  void name(Symbol s) {
    if (s.valid())
      out += interner.str(s);
    else
      out += "_";
  }

  void dump_type(const TypeNode *t) {
    if (!t) {
      out += "<null>";
      return;
    }
    out += type_node_kind_str(t->kind);
    if (t->name.valid()) {
      out += "(";
      name(t->name);
      out += ")";
    } else if (t->kind == TypeNodeKind::Bits && t->bits_width > 0) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "(%lld)", (long long)t->bits_width);
      out += buf;
    }
    if (t->kind == TypeNodeKind::Fn || t->kind == TypeNodeKind::Tuple ||
        t->kind == TypeNodeKind::App) {
      out += "[";
      for (u32 i = 0; i < t->n_children; i++) {
        if (i)
          out += ", ";
        dump_type(t->children[i]);
      }
      out += "]";
      if (t->kind == TypeNodeKind::Fn) {
        out += " -> ";
        dump_type(t->result);
      }
    }
    if (t->kind == TypeNodeKind::Vector || t->kind == TypeNodeKind::FVector ||
        t->kind == TypeNodeKind::List) {
      out += "<";
      dump_type(t->elem);
      out += ">";
    }
  }

  void dump_pattern(const Pattern *p) {
    if (!p) {
      indent();
      out += "<null pat>\n";
      return;
    }
    indent();
    out += pat_kind_str(p->kind);
    switch (p->kind) {
    case PatKind::Var:
    case PatKind::As:
    case PatKind::Constructor:
    case PatKind::BitsLit:
    case PatKind::StringLit:
      if (p->name.valid()) {
        out += " ";
        name(p->name);
      }
      break;
    case PatKind::IntLit: {
      char buf[32];
      std::snprintf(buf, sizeof(buf), " %lld", (long long)p->int_val);
      out += buf;
      break;
    }
    case PatKind::BoolLit:
      out += p->bool_val ? " true" : " false";
      break;
    default:
      break;
    }
    out += "\n";
    indent_++;
    if (p->inner)
      dump_pattern(p->inner);
    if (p->ty) {
      indent();
      out += ": ";
      dump_type(p->ty);
      out += "\n";
    }
    for (u32 i = 0; i < p->n_children; i++)
      dump_pattern(p->children[i]);
    for (u32 i = 0; i < p->n_fields; i++) {
      indent();
      out += "field ";
      name(p->fields[i].name);
      out += "\n";
      indent_++;
      if (p->fields[i].pat)
        dump_pattern(p->fields[i].pat);
      indent_--;
    }
    indent_--;
  }

  void dump_expr(const Expr *e) {
    if (!e) {
      indent();
      out += "<null expr>\n";
      return;
    }
    indent();
    out += expr_kind_str(e->kind);
    switch (e->kind) {
    case ExprKind::IntLit: {
      char buf[32];
      std::snprintf(buf, sizeof(buf), " %lld", (long long)e->int_val);
      out += buf;
      break;
    }
    case ExprKind::BoolLit:
      out += e->bool_val ? " true" : " false";
      break;
    case ExprKind::StringLit:
    case ExprKind::BitsLit:
    case ExprKind::Var:
    case ExprKind::Call:
    case ExprKind::Field:
      if (e->name.valid()) {
        out += " ";
        name(e->name);
      }
      break;
    default:
      break;
    }
    out += "\n";
    indent_++;
    if (e->cond) {
      indent();
      out += "cond:\n";
      indent_++;
      dump_expr(e->cond);
      indent_--;
    }
    if (e->then_e) {
      indent();
      out += "then:\n";
      indent_++;
      dump_expr(e->then_e);
      indent_--;
    }
    if (e->else_e) {
      indent();
      out += "else:\n";
      indent_++;
      dump_expr(e->else_e);
      indent_--;
    }
    if (e->pat) {
      indent();
      out += "pat:\n";
      indent_++;
      dump_pattern(e->pat);
      indent_--;
    }
    if (e->value) {
      indent();
      out += "value:\n";
      indent_++;
      dump_expr(e->value);
      indent_--;
    }
    if (e->body) {
      indent();
      out += (e->kind == ExprKind::Match ? "scrut:\n" : "body:\n");
      indent_++;
      dump_expr(e->body);
      indent_--;
    }
    if (e->ty) {
      indent();
      out += "ty: ";
      dump_type(e->ty);
      out += "\n";
    }
    for (u32 i = 0; i < e->n_children; i++)
      dump_expr(e->children[i]);
    for (u32 i = 0; i < e->n_fields; i++) {
      indent();
      out += "field ";
      name(e->fields[i].name);
      out += ":\n";
      indent_++;
      dump_expr(e->fields[i].value);
      indent_--;
    }
    for (u32 i = 0; i < e->n_arms; i++) {
      indent();
      out += "arm:\n";
      indent_++;
      dump_pattern(e->arms[i].pat);
      if (e->arms[i].guard) {
        indent();
        out += "guard:\n";
        indent_++;
        dump_expr(e->arms[i].guard);
        indent_--;
      }
      dump_expr(e->arms[i].body);
      indent_--;
    }
    if (e->iter_lo) {
      indent();
      out += "iter_lo:\n";
      indent_++;
      dump_expr(e->iter_lo);
      indent_--;
    }
    if (e->iter_hi) {
      indent();
      out += "iter_hi:\n";
      indent_++;
      dump_expr(e->iter_hi);
      indent_--;
    }
    indent_--;
  }

  void dump_decl(const Decl *d) {
    if (!d)
      return;
    const char *k = "?";
    switch (d->kind) {
    case DeclKind::Default:
      k = "Default";
      break;
    case DeclKind::ValSpec:
      k = "ValSpec";
      break;
    case DeclKind::FunDef:
      k = "FunDef";
      break;
    case DeclKind::Let:
      k = "Let";
      break;
    case DeclKind::TypeAlias:
      k = "TypeAlias";
      break;
    case DeclKind::StructDef:
      k = "StructDef";
      break;
    case DeclKind::UnionDef:
      k = "UnionDef";
      break;
    case DeclKind::EnumDef:
      k = "EnumDef";
      break;
    case DeclKind::RegisterDef:
      k = "RegisterDef";
      break;
    case DeclKind::Pragma:
      k = "Pragma";
      break;
    case DeclKind::Include:
      k = "Include";
      break;
    case DeclKind::Scattered:
      k = "Scattered";
      break;
    case DeclKind::Clause:
      k = "Clause";
      break;
    case DeclKind::Mapping:
      k = "Mapping";
      break;
    case DeclKind::Bitfield:
      k = "Bitfield";
      break;
    case DeclKind::Overload:
      k = "Overload";
      break;
    case DeclKind::Infix:
      k = "Infix";
      break;
    case DeclKind::Constraint:
      k = "Constraint";
      break;
    case DeclKind::Fixity:
      k = "Fixity";
      break;
    case DeclKind::Operator:
      k = "Operator";
      break;
    }
    out += k;
    out += " ";
    name(d->name);
    if (d->is_clause)
      out += " [clause]";
    out += "\n";
    indent_++;
    if (d->type) {
      indent();
      out += "type: ";
      dump_type(d->type);
      out += "\n";
    }
    if (d->kind == DeclKind::FunDef && d->fun) {
      const FunDef *f = d->fun;
      for (u32 i = 0; i < f->n_params; i++) {
        indent();
        out += "param ";
        name(f->params[i]->name);
        if (f->params[i]->ty) {
          out += " : ";
          dump_type(f->params[i]->ty);
        }
        out += "\n";
      }
      if (f->return_ty) {
        indent();
        out += "return: ";
        dump_type(f->return_ty);
        out += "\n";
      }
      if (f->param_pat) {
        indent();
        out += "param_pat:\n";
        indent_++;
        dump_pattern(f->param_pat);
        indent_--;
      }
      if (f->clause_guard) {
        indent();
        out += "clause_guard:\n";
        indent_++;
        dump_expr(f->clause_guard);
        indent_--;
      }
      if (f->body) {
        indent();
        out += "body:\n";
        indent_++;
        dump_expr(f->body);
        indent_--;
      }
    }
    if (d->expr) {
      indent();
      out += "expr:\n";
      indent_++;
      dump_expr(d->expr);
      indent_--;
    }
    for (u32 i = 0; i < d->n_fields; i++) {
      indent();
      out += "field ";
      name(d->fields[i].name);
      if (d->fields[i].ty) {
        out += " : ";
        dump_type(d->fields[i].ty);
      }
      out += "\n";
    }
    for (u32 i = 0; i < d->n_union_vars; i++) {
      indent();
      out += "variant ";
      name(d->union_vars[i].name);
      if (d->union_vars[i].ty) {
        out += " : ";
        dump_type(d->union_vars[i].ty);
      }
      out += "\n";
    }
    for (u32 i = 0; i < d->n_enum_vars; i++) {
      indent();
      out += "enum ";
      name(d->enum_vars[i].name);
      out += "\n";
    }
    indent_--;
  }
};

} // namespace

std::string ast_dump(const std::vector<File> &files, const Interner &interner) {
  Dumper d(interner);
  for (const File &f : files) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "; --- file %u ---\n", f.file_id);
    d.out += buf;
    for (u32 i = 0; i < f.n_decls; i++)
      d.dump_decl(f.decls[i]);
    d.out += "\n";
  }
  return d.out;
}

} // namespace sail
