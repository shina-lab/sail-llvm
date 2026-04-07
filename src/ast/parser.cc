// Phase 1 parser: minimal Sail subset.
//
// Supports:
//   default Order (dec|inc)
//   function name() -> type = expr
//   function name() = expr               (return type inferred to unit)
//   val name : type
//   let name = expr
//   Block: { e1; e2; ...; eN }
//   Calls: f(arg1, arg2)
//   Literals: integer, string, true/false, ()
//   if c then a else b
//   Variable references
//
// Phase 2 will extend this with full Sail grammar (forall, scattered,
// pattern matching, etc.). The structure here is designed for that
// extension.

#include "ast/parser.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace sail {

namespace {

class Parser {
public:
  Parser(const std::vector<Token> &tokens, uint32_t file_id, Arena &arena,
         Interner &interner, DiagEngine &diag)
      : toks_(tokens),
        file_id_(file_id),
        arena_(arena),
        interner_(interner),
        diag_(diag) {}

  File parse() {
    std::vector<Decl *> decls;
    while (!at(TokKind::Eof)) {
      Decl *d = parse_decl();
      if (d) decls.push_back(d);
      else if (!at(TokKind::Eof)) advance();  // recover
    }
    File f;
    f.file_id = file_id_;
    f.n_decls = uint32_t(decls.size());
    f.decls = arena_.copy_array(decls.data(), decls.size());
    return f;
  }

private:
  const std::vector<Token> &toks_;
  uint32_t file_id_;
  Arena &arena_;
  Interner &interner_;
  DiagEngine &diag_;
  size_t pos_ = 0;

  // ---- Token helpers ----
  const Token &peek(size_t n = 0) const { return toks_[pos_ + n]; }
  bool at(TokKind k) const { return peek().kind == k; }
  bool at_kw(TokKind k) const { return peek().kind == k; }

  const Token &advance() {
    const Token &t = toks_[pos_];
    if (pos_ + 1 < toks_.size()) pos_++;
    return t;
  }

  bool consume(TokKind k) {
    if (at(k)) {
      advance();
      return true;
    }
    return false;
  }

  bool expect(TokKind k, const char *what) {
    if (consume(k)) return true;
    diag_.error(peek().loc,
                std::string("expected ") + what + ", got " +
                    tok_kind_name(peek().kind));
    return false;
  }

  SourceRange range_from(SourceLoc start) {
    return SourceRange{start, peek().loc};
  }

  // ---- Top-level decl ----
  Decl *parse_decl() {
    SourceLoc start = peek().loc;
    switch (peek().kind) {
      case TokKind::Kw_default: return parse_default(start);
      case TokKind::Kw_function: return parse_function(start);
      case TokKind::Kw_val: return parse_val(start);
      case TokKind::Kw_let: return parse_let_decl(start);
      default:
        diag_.error(peek().loc, std::string("expected top-level declaration, got ") +
                                    tok_kind_name(peek().kind));
        advance();
        return nullptr;
    }
  }

  Decl *parse_default(SourceLoc start) {
    expect(TokKind::Kw_default, "'default'");
    Decl *d = arena_.make<Decl>();
    d->kind = DeclKind::Default;
    if (consume(TokKind::Kw_Order)) {
      if (consume(TokKind::Kw_dec)) d->default_dec = true;
      else if (consume(TokKind::Kw_inc)) d->default_dec = false;
      else diag_.error(peek().loc, "expected 'dec' or 'inc'");
    } else {
      // Skip unrecognised default for now.
      while (!at(TokKind::Eof) && !at(TokKind::Kw_function) &&
             !at(TokKind::Kw_val) && !at(TokKind::Kw_let) &&
             !at(TokKind::Kw_default))
        advance();
    }
    d->range = range_from(start);
    return d;
  }

  Decl *parse_function(SourceLoc start) {
    expect(TokKind::Kw_function, "'function'");
    if (!at(TokKind::Ident)) {
      diag_.error(peek().loc, "expected function name");
      return nullptr;
    }
    Symbol name = peek().value;
    advance();

    // Optional parameter list
    std::vector<Param *> params;
    if (consume(TokKind::LParen)) {
      while (!at(TokKind::RParen) && !at(TokKind::Eof)) {
        Param *p = arena_.make<Param>();
        p->range.begin = peek().loc;
        if (at(TokKind::Ident)) {
          p->name = peek().value;
          advance();
        } else if (at(TokKind::Underscore)) {
          advance();
        } else {
          diag_.error(peek().loc, "expected parameter name");
          break;
        }
        // Optional type annotation: x : ty
        if (consume(TokKind::Colon)) {
          p->ty = parse_type();
        }
        p->range.end = peek().loc;
        params.push_back(p);
        if (!consume(TokKind::Comma)) break;
      }
      expect(TokKind::RParen, "')'");
    }

    // Optional return type
    TypeNode *ret_ty = nullptr;
    if (consume(TokKind::Arrow)) {
      ret_ty = parse_type();
    }

    expect(TokKind::Equal, "'='");
    Expr *body = parse_expr();

    FunDef *fd = arena_.make<FunDef>();
    fd->name = name;
    fd->n_params = uint32_t(params.size());
    fd->params = arena_.copy_array(params.data(), params.size());
    fd->return_ty = ret_ty;
    fd->body = body;

    Decl *d = arena_.make<Decl>();
    d->kind = DeclKind::FunDef;
    d->name = name;
    d->fun = fd;
    d->range = range_from(start);
    return d;
  }

  Decl *parse_val(SourceLoc start) {
    expect(TokKind::Kw_val, "'val'");
    if (!at(TokKind::Ident)) {
      diag_.error(peek().loc, "expected val name");
      return nullptr;
    }
    Symbol name = peek().value;
    advance();
    expect(TokKind::Colon, "':'");
    TypeNode *ty = parse_type();
    Decl *d = arena_.make<Decl>();
    d->kind = DeclKind::ValSpec;
    d->name = name;
    d->type = ty;
    d->range = range_from(start);
    return d;
  }

  Decl *parse_let_decl(SourceLoc start) {
    expect(TokKind::Kw_let, "'let'");
    if (!at(TokKind::Ident)) {
      diag_.error(peek().loc, "expected name");
      return nullptr;
    }
    Symbol name = peek().value;
    advance();
    expect(TokKind::Equal, "'='");
    Expr *e = parse_expr();
    Decl *d = arena_.make<Decl>();
    d->kind = DeclKind::Let;
    d->name = name;
    d->expr = e;
    d->range = range_from(start);
    return d;
  }

  // ---- Type expressions ----
  TypeNode *parse_type() {
    SourceLoc start = peek().loc;
    TypeNode *t = arena_.make<TypeNode>();
    t->range.begin = start;
    switch (peek().kind) {
      case TokKind::Kw_unit: advance(); t->kind = TypeNodeKind::Unit; break;
      case TokKind::Kw_bool: advance(); t->kind = TypeNodeKind::Bool; break;
      case TokKind::Kw_int: advance(); t->kind = TypeNodeKind::Int; break;
      case TokKind::Kw_string: advance(); t->kind = TypeNodeKind::String; break;
      case TokKind::Kw_bits: {
        advance();
        t->kind = TypeNodeKind::Bits;
        if (consume(TokKind::LParen)) {
          if (at(TokKind::IntLit)) {
            t->bits_width = std::strtoll(
                std::string(interner_.str(peek().value)).c_str(), nullptr, 10);
            advance();
          }
          expect(TokKind::RParen, "')'");
        }
        break;
      }
      case TokKind::Ident:
        t->kind = TypeNodeKind::Named;
        t->name = peek().value;
        advance();
        break;
      case TokKind::LParen: {
        advance();
        // Tuple or grouped
        std::vector<TypeNode *> elems;
        if (!at(TokKind::RParen)) {
          elems.push_back(parse_type());
          while (consume(TokKind::Comma)) elems.push_back(parse_type());
        }
        expect(TokKind::RParen, "')'");
        if (elems.size() == 1) {
          *t = *elems[0];
        } else {
          t->kind = TypeNodeKind::Tuple;
          t->n_children = uint32_t(elems.size());
          t->children = arena_.copy_array(elems.data(), elems.size());
        }
        break;
      }
      default:
        diag_.error(peek().loc, std::string("expected type, got ") +
                                    tok_kind_name(peek().kind));
        advance();
        t->kind = TypeNodeKind::Unit;
        break;
    }
    t->range.end = peek().loc;
    // Function arrow: ty -> ty
    if (consume(TokKind::Arrow)) {
      TypeNode *ret = parse_type();
      TypeNode *fn = arena_.make<TypeNode>();
      fn->kind = TypeNodeKind::Fn;
      fn->n_children = 1;
      TypeNode *params[1] = {t};
      fn->children = arena_.copy_array<TypeNode *>(params, 1);
      fn->result = ret;
      fn->range.begin = start;
      fn->range.end = peek().loc;
      return fn;
    }
    return t;
  }

  // ---- Expressions ----
  Expr *parse_expr() {
    return parse_expr_assign();
  }

  Expr *parse_expr_assign() {
    Expr *lhs = parse_expr_or();
    if (at(TokKind::Equal) && lhs && lhs->kind == ExprKind::Var) {
      SourceLoc loc = peek().loc;
      advance();
      Expr *rhs = parse_expr_assign();
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::Assign;
      e->name = lhs->name;
      e->value = rhs;
      e->range.begin = lhs->range.begin;
      e->range.end = peek().loc;
      (void)loc;
      return e;
    }
    return lhs;
  }

  // Tiny precedence-climbing for binary infix ops.
  // Phase 1 only needs the built-in operators.
  int infix_prec(TokKind k) {
    switch (k) {
      case TokKind::PipePipe: return 2;
      case TokKind::AmpAmp: return 3;
      case TokKind::EqualEqual:
      case TokKind::BangEqual:
      case TokKind::Lt:
      case TokKind::Le:
      case TokKind::Gt:
      case TokKind::Ge: return 4;
      case TokKind::Plus:
      case TokKind::Minus: return 5;
      case TokKind::Star:
      case TokKind::Slash:
      case TokKind::Percent: return 6;
      case TokKind::Amp:
      case TokKind::Pipe:
      case TokKind::Caret: return 4;
      default: return -1;
    }
  }

  const char *infix_name(TokKind k) {
    switch (k) {
      case TokKind::PipePipe: return "||";
      case TokKind::AmpAmp: return "&&";
      case TokKind::EqualEqual: return "==";
      case TokKind::BangEqual: return "!=";
      case TokKind::Lt: return "<";
      case TokKind::Le: return "<=";
      case TokKind::Gt: return ">";
      case TokKind::Ge: return ">=";
      case TokKind::Plus: return "+";
      case TokKind::Minus: return "-";
      case TokKind::Star: return "*";
      case TokKind::Slash: return "/";
      case TokKind::Percent: return "%";
      case TokKind::Amp: return "&";
      case TokKind::Pipe: return "|";
      case TokKind::Caret: return "^";
      default: return "?";
    }
  }

  Expr *parse_expr_or() { return parse_expr_binop(1); }

  Expr *parse_expr_binop(int min_prec) {
    Expr *lhs = parse_expr_unary();
    while (true) {
      int prec = infix_prec(peek().kind);
      if (prec < min_prec) break;
      TokKind op = peek().kind;
      SourceLoc op_loc = peek().loc;
      advance();
      Expr *rhs = parse_expr_binop(prec + 1);  // left-assoc
      Expr *call = arena_.make<Expr>();
      call->kind = ExprKind::Call;
      call->name = interner_.intern(infix_name(op));
      Expr *args[2] = {lhs, rhs};
      call->n_children = 2;
      call->children = arena_.copy_array<Expr *>(args, 2);
      call->range.begin = lhs->range.begin;
      call->range.end = peek().loc;
      (void)op_loc;
      lhs = call;
    }
    return lhs;
  }

  Expr *parse_expr_unary() {
    if (at(TokKind::Minus) || at(TokKind::Bang) || at(TokKind::Tilde)) {
      TokKind op = peek().kind;
      SourceLoc start = peek().loc;
      advance();
      Expr *operand = parse_expr_unary();
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::Call;
      e->name = interner_.intern(op == TokKind::Minus
                                     ? "neg"
                                     : (op == TokKind::Bang ? "not" : "~"));
      Expr *args[1] = {operand};
      e->n_children = 1;
      e->children = arena_.copy_array<Expr *>(args, 1);
      e->range.begin = start;
      e->range.end = peek().loc;
      return e;
    }
    return parse_expr_postfix();
  }

  Expr *parse_expr_postfix() {
    Expr *e = parse_expr_primary();
    while (true) {
      if (at(TokKind::LParen)) {
        // Call
        SourceLoc start = e ? e->range.begin : peek().loc;
        advance();
        std::vector<Expr *> args;
        if (!at(TokKind::RParen)) {
          args.push_back(parse_expr());
          while (consume(TokKind::Comma)) args.push_back(parse_expr());
        }
        expect(TokKind::RParen, "')'");
        Expr *call = arena_.make<Expr>();
        call->kind = ExprKind::Call;
        call->name = e ? e->name : Symbol{};
        call->n_children = uint32_t(args.size());
        call->children = arena_.copy_array(args.data(), args.size());
        call->range.begin = start;
        call->range.end = peek().loc;
        e = call;
      } else {
        break;
      }
    }
    return e;
  }

  Expr *parse_expr_primary() {
    SourceLoc start = peek().loc;
    if (at(TokKind::IntLit)) {
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::IntLit;
      e->int_val = std::strtoll(
          std::string(interner_.str(peek().value)).c_str(), nullptr, 10);
      advance();
      e->range = range_from(start);
      return e;
    }
    if (at(TokKind::StringLit)) {
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::StringLit;
      e->name = peek().value;
      advance();
      e->range = range_from(start);
      return e;
    }
    if (at(TokKind::BitsLit)) {
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::BitsLit;
      e->name = peek().value;
      advance();
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_true)) {
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::BoolLit;
      e->bool_val = true;
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_false)) {
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::BoolLit;
      e->bool_val = false;
      e->range = range_from(start);
      return e;
    }
    if (at(TokKind::Ident)) {
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::Var;
      e->name = peek().value;
      advance();
      e->range = range_from(start);
      return e;
    }
    if (at(TokKind::LParen)) {
      advance();
      if (consume(TokKind::RParen)) {
        Expr *e = arena_.make<Expr>();
        e->kind = ExprKind::UnitLit;
        e->range = range_from(start);
        return e;
      }
      Expr *first = parse_expr();
      if (consume(TokKind::Comma)) {
        // Tuple
        std::vector<Expr *> elems = {first};
        elems.push_back(parse_expr());
        while (consume(TokKind::Comma)) elems.push_back(parse_expr());
        expect(TokKind::RParen, "')'");
        Expr *e = arena_.make<Expr>();
        e->kind = ExprKind::Tuple;
        e->n_children = uint32_t(elems.size());
        e->children = arena_.copy_array(elems.data(), elems.size());
        e->range = range_from(start);
        return e;
      }
      expect(TokKind::RParen, "')'");
      return first;
    }
    if (at(TokKind::LBrace)) {
      return parse_block();
    }
    if (consume(TokKind::Kw_if)) {
      Expr *cond = parse_expr();
      expect(TokKind::Kw_then, "'then'");
      Expr *then_e = parse_expr();
      Expr *else_e = nullptr;
      if (consume(TokKind::Kw_else)) {
        else_e = parse_expr();
      }
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::If;
      e->cond = cond;
      e->then_e = then_e;
      e->else_e = else_e;
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_let)) {
      // let pat = e in e2
      Pattern *p = parse_pattern();
      expect(TokKind::Equal, "'='");
      Expr *value = parse_expr();
      expect(TokKind::Kw_in, "'in'");
      Expr *body = parse_expr();
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::Let;
      e->pat = p;
      e->value = value;
      e->body = body;
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_return)) {
      Expr *e = arena_.make<Expr>();
      e->kind = ExprKind::Return;
      if (!at(TokKind::Semicolon) && !at(TokKind::RBrace))
        e->value = parse_expr();
      e->range = range_from(start);
      return e;
    }
    diag_.error(peek().loc, std::string("expected expression, got ") +
                                tok_kind_name(peek().kind));
    advance();
    Expr *e = arena_.make<Expr>();
    e->kind = ExprKind::UnitLit;
    e->range = range_from(start);
    return e;
  }

  Expr *parse_block() {
    SourceLoc start = peek().loc;
    expect(TokKind::LBrace, "'{'");
    std::vector<Expr *> stmts;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      Expr *e = parse_expr();
      if (e) stmts.push_back(e);
      if (!consume(TokKind::Semicolon)) break;
    }
    expect(TokKind::RBrace, "'}'");
    Expr *block = arena_.make<Expr>();
    block->kind = ExprKind::Block;
    block->n_children = uint32_t(stmts.size());
    block->children = arena_.copy_array(stmts.data(), stmts.size());
    block->range = range_from(start);
    return block;
  }

  Pattern *parse_pattern() {
    SourceLoc start = peek().loc;
    Pattern *p = arena_.make<Pattern>();
    if (consume(TokKind::Underscore)) {
      p->kind = PatKind::Wildcard;
    } else if (at(TokKind::Ident)) {
      p->kind = PatKind::Var;
      p->name = peek().value;
      advance();
    } else if (at(TokKind::IntLit)) {
      p->kind = PatKind::IntLit;
      p->int_val = std::strtoll(
          std::string(interner_.str(peek().value)).c_str(), nullptr, 10);
      advance();
    } else if (at(TokKind::Kw_true)) {
      advance(); p->kind = PatKind::BoolLit; p->bool_val = true;
    } else if (at(TokKind::Kw_false)) {
      advance(); p->kind = PatKind::BoolLit; p->bool_val = false;
    } else {
      diag_.error(peek().loc, "expected pattern");
      p->kind = PatKind::Wildcard;
    }
    p->range = SourceRange{start, peek().loc};
    return p;
  }
};

}  // namespace

File parse_file(const std::vector<Token> &tokens, uint32_t file_id,
                Arena &arena, Interner &interner, DiagEngine &diag) {
  Parser p(tokens, file_id, arena, interner, diag);
  return p.parse();
}

}  // namespace sail
