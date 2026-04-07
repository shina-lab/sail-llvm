// Phase 3 SIR builder.
//
// Walks the elaborated AST and produces SIR. Supports the subset needed
// for arithmetic, control flow, and function calls between user-defined
// Sail functions. Pattern matching, polymorphism, exceptions, and
// bitvector operations beyond fixed widths come later.

#include "ir/sir_build.h"

#include <cstring>
#include <string>
#include <unordered_map>

namespace sail {

namespace {

SType lower_type(const Type *t) {
  if (!t) return st(SKind::Unit);
  switch (t->kind) {
    case TypeKind::Unit: return st(SKind::Unit);
    case TypeKind::Bool: return st(SKind::Bool);
    case TypeKind::Int: return st(SKind::FInt, 64);
    case TypeKind::String: return st(SKind::Str);
    case TypeKind::Bits:
      return st(SKind::FBits, uint32_t(t->width ? t->width : 64));
    default: return st(SKind::Unit);
  }
}

bool is_known_arith_op(const std::string &name) {
  return name == "+" || name == "-" || name == "*" || name == "/" ||
         name == "%" || name == "&" || name == "|" || name == "^" ||
         name == "<<" || name == ">>" || name == ">>>";
}
bool is_known_cmp_op(const std::string &name) {
  return name == "==" || name == "!=" || name == "<" || name == "<=" ||
         name == ">" || name == ">=";
}

class Builder {
public:
  Builder(const ElaboratedProgram &prog, Interner &interner, DiagEngine &diag,
          SModule *out)
      : prog_(prog), interner_(interner), diag_(diag), out_(out) {}

  void build() {
    // Externs the runtime always provides.
    add_extern("sail_print_endline", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_prerr_endline", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_print_int", st(SKind::Unit), {st(SKind::FInt, 64)});

    for (FunDef *fd : prog_.functions) {
      build_function(fd);
    }
  }

private:
  const ElaboratedProgram &prog_;
  Interner &interner_;
  DiagEngine &diag_;
  SModule *out_;

  SFunction *cur_ = nullptr;
  // Local name -> ValueId. Updated as the function body is walked.
  std::unordered_map<uint32_t, ValueId> locals_;

  void add_extern(const char *name, SType ret, std::vector<SType> params) {
    SModule::Extern e;
    e.name = interner_.intern(name);
    e.ret = ret;
    e.params = std::move(params);
    out_->externs.push_back(e);
  }

  void build_function(FunDef *fd) {
    SFunction f;
    f.name = fd->name;
    auto it = prog_.globals.find(fd->name.id);
    if (it != prog_.globals.end()) {
      const Type *fnt = it->second;
      if (fnt && fnt->kind == TypeKind::Fn) {
        for (uint32_t i = 0; i < fnt->n_children; i++)
          f.param_tys.push_back(lower_type(fnt->children[i]));
        f.return_ty = lower_type(fnt->result);
      }
    }
    // Default if no signature found.
    if (f.param_tys.empty() && fd->n_params > 0) {
      for (uint32_t i = 0; i < fd->n_params; i++) f.param_tys.push_back(st(SKind::FInt, 64));
    }
    if (f.return_ty.k == SKind::Unit && fd->return_ty == nullptr) {
      // leave as Unit
    }
    out_->functions.push_back(f);
    cur_ = &out_->functions.back();
    locals_.clear();
    for (uint32_t i = 0; i < fd->n_params; i++) {
      ValueId v = cur_->fresh();
      if (fd->params[i]->name.valid())
        locals_[fd->params[i]->name.id] = v;
    }
    ValueId result = lower_expr(fd->body);
    SInstr ret;
    ret.k = IKind::Ret;
    ret.ty = cur_->return_ty;
    if (cur_->return_ty.k != SKind::Unit && result != kInvalidValue) {
      ret.args.push_back(result);
    }
    cur_->instrs.push_back(std::move(ret));
  }

  ValueId emit(SInstr instr) {
    if (instr.k != IKind::Ret && instr.k != IKind::Store &&
        instr.k != IKind::Br && instr.k != IKind::CondBr &&
        instr.k != IKind::Label) {
      instr.result = cur_->fresh();
    }
    ValueId r = instr.result;
    cur_->instrs.push_back(std::move(instr));
    return r;
  }

  ValueId emit_const_int(int64_t v, uint32_t width = 64) {
    SInstr i;
    i.k = IKind::ConstInt;
    i.ty = st(SKind::FInt, width);
    i.int_val = v;
    return emit(std::move(i));
  }

  ValueId lower_expr(Expr *e) {
    if (!e) return kInvalidValue;
    switch (e->kind) {
      case ExprKind::IntLit: {
        SInstr i;
        i.k = IKind::ConstInt;
        i.ty = st(SKind::FInt, 64);
        i.int_val = e->int_val;
        return emit(std::move(i));
      }
      case ExprKind::StringLit: {
        SInstr i;
        i.k = IKind::ConstStr;
        i.ty = st(SKind::Str);
        i.str_val = e->name;
        return emit(std::move(i));
      }
      case ExprKind::BoolLit: {
        SInstr i;
        i.k = IKind::ConstBool;
        i.ty = st(SKind::Bool);
        i.bool_val = e->bool_val;
        return emit(std::move(i));
      }
      case ExprKind::UnitLit: {
        SInstr i;
        i.k = IKind::ConstUnit;
        i.ty = st(SKind::Unit);
        return emit(std::move(i));
      }
      case ExprKind::Var: {
        auto it = locals_.find(e->name.id);
        if (it != locals_.end()) return it->second;
        diag_.error(e->range.begin,
                    std::string("unresolved variable: ") +
                        std::string(interner_.str(e->name)));
        return kInvalidValue;
      }
      case ExprKind::Block: {
        ValueId last = kInvalidValue;
        for (uint32_t i = 0; i < e->n_children; i++) {
          last = lower_expr(e->children[i]);
        }
        return last;
      }
      case ExprKind::Call: {
        std::string name(interner_.str(e->name));
        // Built-in arithmetic / comparison operators.
        if (is_known_arith_op(name) && e->n_children == 2) {
          ValueId a = lower_expr(e->children[0]);
          ValueId b = lower_expr(e->children[1]);
          SInstr i;
          i.ty = st(SKind::FInt, 64);
          if (name == "+") i.k = IKind::Add;
          else if (name == "-") i.k = IKind::Sub;
          else if (name == "*") i.k = IKind::Mul;
          else if (name == "/") i.k = IKind::SDiv;
          else if (name == "%") i.k = IKind::SRem;
          else if (name == "&") i.k = IKind::And;
          else if (name == "|") i.k = IKind::Or;
          else if (name == "^") i.k = IKind::Xor;
          else if (name == "<<") i.k = IKind::Shl;
          else if (name == ">>") i.k = IKind::LShr;
          else if (name == ">>>") i.k = IKind::AShr;
          i.args = {a, b};
          return emit(std::move(i));
        }
        if (is_known_cmp_op(name) && e->n_children == 2) {
          ValueId a = lower_expr(e->children[0]);
          ValueId b = lower_expr(e->children[1]);
          SInstr i;
          i.ty = st(SKind::Bool);
          if (name == "==") i.k = IKind::ICmpEq;
          else if (name == "!=") i.k = IKind::ICmpNe;
          else if (name == "<") i.k = IKind::ICmpSLt;
          else if (name == "<=") i.k = IKind::ICmpSLe;
          else if (name == ">") i.k = IKind::ICmpSGt;
          else if (name == ">=") i.k = IKind::ICmpSGe;
          i.args = {a, b};
          return emit(std::move(i));
        }
        // Unary built-ins
        if (name == "neg" && e->n_children == 1) {
          ValueId x = lower_expr(e->children[0]);
          SInstr i;
          i.k = IKind::Neg;
          i.ty = st(SKind::FInt, 64);
          i.args = {x};
          return emit(std::move(i));
        }
        if (name == "not" && e->n_children == 1) {
          ValueId x = lower_expr(e->children[0]);
          SInstr i;
          i.k = IKind::Not;
          i.ty = st(SKind::Bool);
          i.args = {x};
          return emit(std::move(i));
        }
        // Map Sail names to runtime names for builtins.
        Symbol callee;
        if (name == "print_endline")
          callee = interner_.intern("sail_print_endline");
        else if (name == "prerr_endline")
          callee = interner_.intern("sail_prerr_endline");
        else if (name == "print_int")
          callee = interner_.intern("sail_print_int");
        else
          callee = e->name;

        std::vector<ValueId> args;
        for (uint32_t i = 0; i < e->n_children; i++)
          args.push_back(lower_expr(e->children[i]));
        SInstr i;
        i.k = IKind::Call;
        i.callee = callee;
        i.args = std::move(args);
        // Determine result type from elaborated AST or, failing that, from
        // the global signature for the callee.
        i.ty = lower_type(static_cast<Type *>(e->type));
        return emit(std::move(i));
      }
      case ExprKind::Let: {
        ValueId v = lower_expr(e->value);
        if (e->pat && e->pat->kind == PatKind::Var && e->pat->name.valid())
          locals_[e->pat->name.id] = v;
        // Expression-form let has a body; statement-form let has no body
        // and the bound name lives until the end of the surrounding block.
        if (e->body) return lower_expr(e->body);
        return kInvalidValue;
      }
      case ExprKind::Return: {
        ValueId v = e->value ? lower_expr(e->value) : kInvalidValue;
        SInstr ret;
        ret.k = IKind::Ret;
        ret.ty = cur_->return_ty;
        if (v != kInvalidValue && cur_->return_ty.k != SKind::Unit)
          ret.args.push_back(v);
        cur_->instrs.push_back(std::move(ret));
        return kInvalidValue;
      }
      default:
        diag_.error(e->range.begin, "expression form not yet implemented in SIR");
        return kInvalidValue;
    }
    return kInvalidValue;
  }
};

}  // namespace

void build_sir(const std::vector<File> &files, const ElaboratedProgram &prog,
               Interner &interner, DiagEngine &diag, SModule *out) {
  (void)files;
  Builder b(prog, interner, diag, out);
  b.build();
}

}  // namespace sail
