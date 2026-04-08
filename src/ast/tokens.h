#ifndef SAIL_AST_TOKENS_H
#define SAIL_AST_TOKENS_H

#include <cstdint>
#include <string_view>

#include "support/intern.h"
#include "support/source_manager.h"

namespace sail {

enum class TokKind : uint8_t {
  Eof,

  // Literals
  IntLit,
  StringLit,
  BitsLit,  // 0xff, 0b1010 with bitvector context
  Ident,
  TypeVar,  // 'n

  // Keywords (subset for Phase 1; extended in Phase 2)
  Kw_default,
  Kw_Order,
  Kw_dec,
  Kw_inc,
  Kw_function,
  Kw_val,
  Kw_let,
  Kw_in,
  Kw_if,
  Kw_then,
  Kw_else,
  Kw_match,
  Kw_end,
  Kw_unit,
  Kw_bool,
  Kw_int,
  Kw_string,
  Kw_bits,
  Kw_true,
  Kw_false,
  Kw_pure,
  Kw_forall,
  Kw_overload,
  Kw_type,
  Kw_struct,
  Kw_union,
  Kw_enum,
  Kw_register,
  Kw_scattered,
  Kw_clause,
  Kw_throw,
  Kw_try,
  Kw_catch,
  Kw_assert,
  Kw_return,
  Kw_foreach,
  Kw_while,
  Kw_until,
  Kw_repeat,
  Kw_do,
  Kw_to,
  Kw_from,
  Kw_by,
  Kw_implicit,
  Kw_constraint,
  Kw_mapping,
  Kw_bitfield,
  Kw_infix,
  Kw_infixl,
  Kw_infixr,
  Kw_operator,
  Kw_as,
  Kw_var,
  Kw_ref,
  Kw_and,

  // Punctuation
  LParen,
  RParen,
  LBrace,
  RBrace,
  LBracket,
  RBracket,
  Comma,
  Semicolon,
  Colon,
  ColonColon,
  Dot,
  At,
  Arrow,        // ->
  FatArrow,     // =>
  BiArrow,      // <->
  Equal,        // =
  EqualEqual,   // ==
  Bang,         // !
  BangEqual,    // !=
  Lt,
  Le,
  Gt,
  Ge,
  ShiftL,    // <<
  ShiftR,    // >>
  AShiftR,   // >>>
  LtSigned,    // <_s
  LeSigned,    // <=_s
  GtSigned,    // >_s
  GeSigned,    // >=_s
  LtUnsigned,  // <_u
  LeUnsigned,  // <=_u
  GtUnsigned,  // >_u
  GeUnsigned,  // >=_u
  Plus,
  Minus,
  Star,
  Slash,
  Percent,
  Amp,
  AmpAmp,
  Pipe,
  PipePipe,
  Caret,
  Tilde,
  Question,
  Hash,
  HashInclude,  // $include
  HashIfdef,
  HashEndif,
  HashElse,
  HashOption,   // $option
  Underscore,
  // Generic infix-operator token (catch-all for user-defined operators)
  InfixOp,
};

struct Token {
  TokKind kind = TokKind::Eof;
  SourceLoc loc;
  uint32_t length = 0;
  // Payload: for Ident/TypeVar/InfixOp/StringLit, the interned name.
  // For IntLit/BitsLit, the literal as text (interned).
  Symbol value;

  bool is(TokKind k) const { return kind == k; }
};

// Returns the user-facing string representation of a token kind, e.g.
// `LBrace` -> "{", `Kw_function` -> "function", `IntLit` -> "integer
// literal". Used for error messages and for interning operator names.
const char *tok_kind_str(TokKind k);

}  // namespace sail

#endif
