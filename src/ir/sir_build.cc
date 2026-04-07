// Phase 1 SIR builder. Walks the elaborated AST and produces a flat list
// of SInstrs per function. Phase 3 will introduce basic blocks, phis, and
// general control flow.

#include "ir/sir_build.h"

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
    case TypeKind::Bits: return st(SKind::FBits, uint32_t(t->width));
    default: return st(SKind::Unit);
  }
}

class Builder {
public:
  Builder(const ElaboratedProgram &prog, Interner &interner, DiagEngine &diag,
          SModule *out)
      : prog_(prog), interner_(interner), diag_(diag), out_(out) {}

  void build() {
    // Externs: builtins the runtime provides.
    add_extern("sail_print_endline", st(SKind::Unit), {st(SKind::Str)});
    add_extern("sail_prerr_endline", st(SKind::Unit), {st(SKind::Str)});

    for (FunDef *fd : prog_.functions) {
      build_function(fd);
    }
  }

private:
  const ElaboratedProgram &prog_;
  Interner &interner_;
  DiagEngine &diag_;
  SModule *out_;

  // Within current function:
  SFunction *cur_ = nullptr;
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
      for (uint32_t i = 0; i < fnt->n_children; i++)
        f.param_tys.push_back(lower_type(fnt->children[i]));
      f.return_ty = lower_type(fnt->result);
    }
    out_->functions.push_back(f);
    cur_ = &out_->functions.back();
    locals_.clear();
    // Bind parameter SSA names (parameters are values 0..n-1).
    for (uint32_t i = 0; i < fd->n_params; i++) {
      ValueId v = cur_->fresh();
      locals_[fd->params[i]->name.id] = v;
    }
    ValueId result = lower_expr(fd->body);
    // Emit return.
    SInstr ret;
    ret.k = IKind::Ret;
    ret.ty = cur_->return_ty;
    if (cur_->return_ty.k != SKind::Unit && result != kInvalidValue) {
      ret.args.push_back(result);
    }
    cur_->instrs.push_back(std::move(ret));
  }

  ValueId emit(SInstr instr) {
    if (instr.k != IKind::Ret) {
      instr.result = cur_->fresh();
    }
    ValueId r = instr.result;
    cur_->instrs.push_back(std::move(instr));
    return r;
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
        diag_.error(e->range.begin, "unresolved local in SIR build");
        return kInvalidValue;
      }
      case ExprKind::Block: {
        ValueId last = kInvalidValue;
        for (uint32_t i = 0; i < e->n_children; i++)
          last = lower_expr(e->children[i]);
        return last;
      }
      case ExprKind::Call: {
        std::vector<ValueId> args;
        for (uint32_t i = 0; i < e->n_children; i++)
          args.push_back(lower_expr(e->children[i]));
        SInstr i;
        i.k = IKind::Call;
        // Map Sail name to runtime name for builtins.
        std::string name(interner_.str(e->name));
        if (name == "print_endline")
          i.callee = interner_.intern("sail_print_endline");
        else if (name == "prerr_endline")
          i.callee = interner_.intern("sail_prerr_endline");
        else
          i.callee = e->name;
        i.args = std::move(args);
        // Determine result type from elaborated AST.
        i.ty = lower_type(static_cast<Type *>(e->type));
        return emit(std::move(i));
      }
      case ExprKind::Let: {
        ValueId v = lower_expr(e->value);
        if (e->pat && e->pat->kind == PatKind::Var) {
          locals_[e->pat->name.id] = v;
        }
        return lower_expr(e->body);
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
      case ExprKind::Throw:
      case ExprKind::Try:
      case ExprKind::Match:
      case ExprKind::StructLit:
      case ExprKind::StructUpdate:
      case ExprKind::Field:
      case ExprKind::Index:
      case ExprKind::Cast:
      case ExprKind::Foreach:
      case ExprKind::While:
      case ExprKind::Repeat:
      case ExprKind::Vector:
      case ExprKind::List:
      case ExprKind::Cons:
      case ExprKind::Ref:
      case ExprKind::Deref:
      case ExprKind::Sizeof:
        diag_.error(e->range.begin, "unsupported expression in Phase 1 SIR");
        return kInvalidValue;
    }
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
