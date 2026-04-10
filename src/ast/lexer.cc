#include "ast/lexer.h"

#include <cctype>
#include <cstring>
#include <string_view>
#include <unordered_map>

namespace sail {

const char *tok_kind_str(TokKind k) {
  switch (k) {
  case TokKind::Eof:
    return "end of file";
  case TokKind::IntLit:
    return "integer literal";
  case TokKind::StringLit:
    return "string literal";
  case TokKind::BitsLit:
    return "bitvector literal";
  case TokKind::Ident:
    return "identifier";
  case TokKind::TypeVar:
    return "type variable";

  case TokKind::Kw_default:
    return "default";
  case TokKind::Kw_Order:
    return "Order";
  case TokKind::Kw_dec:
    return "dec";
  case TokKind::Kw_inc:
    return "inc";
  case TokKind::Kw_function:
    return "function";
  case TokKind::Kw_val:
    return "val";
  case TokKind::Kw_let:
    return "let";
  case TokKind::Kw_in:
    return "in";
  case TokKind::Kw_if:
    return "if";
  case TokKind::Kw_then:
    return "then";
  case TokKind::Kw_else:
    return "else";
  case TokKind::Kw_match:
    return "match";
  case TokKind::Kw_end:
    return "end";
  case TokKind::Kw_true:
    return "true";
  case TokKind::Kw_false:
    return "false";
  case TokKind::Kw_pure:
    return "pure";
  case TokKind::Kw_forall:
    return "forall";
  case TokKind::Kw_overload:
    return "overload";
  case TokKind::Kw_type:
    return "type";
  case TokKind::Kw_struct:
    return "struct";
  case TokKind::Kw_union:
    return "union";
  case TokKind::Kw_enum:
    return "enum";
  case TokKind::Kw_register:
    return "register";
  case TokKind::Kw_scattered:
    return "scattered";
  case TokKind::Kw_clause:
    return "clause";
  case TokKind::Kw_throw:
    return "throw";
  case TokKind::Kw_try:
    return "try";
  case TokKind::Kw_catch:
    return "catch";
  case TokKind::Kw_assert:
    return "assert";
  case TokKind::Kw_return:
    return "return";
  case TokKind::Kw_foreach:
    return "foreach";
  case TokKind::Kw_while:
    return "while";
  case TokKind::Kw_until:
    return "until";
  case TokKind::Kw_repeat:
    return "repeat";
  case TokKind::Kw_do:
    return "do";
  case TokKind::Kw_to:
    return "to";
  case TokKind::Kw_from:
    return "from";
  case TokKind::Kw_by:
    return "by";
  case TokKind::Kw_implicit:
    return "implicit";
  case TokKind::Kw_constraint:
    return "constraint";
  case TokKind::Kw_mapping:
    return "mapping";
  case TokKind::Kw_bitfield:
    return "bitfield";
  case TokKind::Kw_infix:
    return "infix";
  case TokKind::Kw_infixl:
    return "infixl";
  case TokKind::Kw_infixr:
    return "infixr";
  case TokKind::Kw_operator:
    return "operator";
  case TokKind::Kw_as:
    return "as";
  case TokKind::Kw_var:
    return "var";
  case TokKind::Kw_ref:
    return "ref";
  case TokKind::Kw_and:
    return "and";
  case TokKind::Kw_newtype:
    return "newtype";
  case TokKind::Kw_config:
    return "config";
  case TokKind::Implies:
    return "==>";
  case TokKind::RotateL:
    return "<<<";

  case TokKind::LParen:
    return "(";
  case TokKind::RParen:
    return ")";
  case TokKind::LBrace:
    return "{";
  case TokKind::RBrace:
    return "}";
  case TokKind::LBracket:
    return "[";
  case TokKind::RBracket:
    return "]";
  case TokKind::Comma:
    return ",";
  case TokKind::Semicolon:
    return ";";
  case TokKind::Colon:
    return ":";
  case TokKind::ColonColon:
    return "::";
  case TokKind::Dot:
    return ".";
  case TokKind::At:
    return "@";
  case TokKind::Arrow:
    return "->";
  case TokKind::FatArrow:
    return "=>";
  case TokKind::BiArrow:
    return "<->";
  case TokKind::Equal:
    return "=";
  case TokKind::EqualEqual:
    return "==";
  case TokKind::Bang:
    return "!";
  case TokKind::BangEqual:
    return "!=";
  case TokKind::Lt:
    return "<";
  case TokKind::Le:
    return "<=";
  case TokKind::Gt:
    return ">";
  case TokKind::Ge:
    return ">=";
  case TokKind::ShiftL:
    return "<<";
  case TokKind::ShiftR:
    return ">>";
  case TokKind::AShiftR:
    return ">>>";
  case TokKind::LtSigned:
    return "<_s";
  case TokKind::LeSigned:
    return "<=_s";
  case TokKind::GtSigned:
    return ">_s";
  case TokKind::GeSigned:
    return ">=_s";
  case TokKind::LtUnsigned:
    return "<_u";
  case TokKind::LeUnsigned:
    return "<=_u";
  case TokKind::GtUnsigned:
    return ">_u";
  case TokKind::GeUnsigned:
    return ">=_u";
  case TokKind::Plus:
    return "+";
  case TokKind::Minus:
    return "-";
  case TokKind::Star:
    return "*";
  case TokKind::Slash:
    return "/";
  case TokKind::Percent:
    return "%";
  case TokKind::Amp:
    return "&";
  case TokKind::AmpAmp:
    return "&&";
  case TokKind::Pipe:
    return "|";
  case TokKind::PipePipe:
    return "||";
  case TokKind::Caret:
    return "^";
  case TokKind::Tilde:
    return "~";
  case TokKind::Question:
    return "?";
  case TokKind::Hash:
    return "#";
  case TokKind::HashInclude:
    return "$include";
  case TokKind::HashIfdef:
    return "$ifdef";
  case TokKind::HashEndif:
    return "$endif";
  case TokKind::HashElse:
    return "$else";
  case TokKind::HashOption:
    return "$option";
  case TokKind::HashIfndef:
    return "$ifndef";
  case TokKind::HashDefine:
    return "$define";
  case TokKind::Underscore:
    return "_";
  case TokKind::InfixOp:
    return "infix operator";
  }
  return "?";
}

namespace {

// `std::isalpha` and friends take an int and behave undefinedly when
// passed a `char` whose top bit is set; the standard wrapper is to
// cast to `unsigned char` first. These thin helpers do the cast in
// one place so the lexer's predicate lambdas read in terms of the
// character itself.
bool is_alpha(char c) { return std::isalpha(static_cast<unsigned char>(c)); }
bool is_alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)); }
bool is_digit(char c) { return std::isdigit(static_cast<unsigned char>(c)); }
bool is_xdigit(char c) { return std::isxdigit(static_cast<unsigned char>(c)); }

struct KwEntry {
  std::string_view name;
  TokKind kind;
};

// `$`-prefixed compile-time directives. Anything not in this table
// stays as a generic Hash token holding the directive name.
const KwEntry kDirectives[] = {
    {"$include", TokKind::HashInclude}, {"$ifdef", TokKind::HashIfdef},
    {"$ifndef", TokKind::HashIfndef},   {"$define", TokKind::HashDefine},
    {"$endif", TokKind::HashEndif},     {"$else", TokKind::HashElse},
    {"$option", TokKind::HashOption},   {"$target_set", TokKind::Hash},
};

// NOTE: type names (`bits`, `int`, `bool`, `string`, `unit`, `bit`, `nat`,
// `real`) are NOT lexer keywords because Sail allows them as ordinary
// identifiers (`let bits : word = ...`). They are recognized in
// parse_type by name instead.
const KwEntry kKeywords[] = {
    {"default", TokKind::Kw_default},
    {"Order", TokKind::Kw_Order},
    {"dec", TokKind::Kw_dec},
    {"inc", TokKind::Kw_inc},
    {"function", TokKind::Kw_function},
    {"val", TokKind::Kw_val},
    {"let", TokKind::Kw_let},
    {"in", TokKind::Kw_in},
    {"if", TokKind::Kw_if},
    {"then", TokKind::Kw_then},
    {"else", TokKind::Kw_else},
    {"match", TokKind::Kw_match},
    {"end", TokKind::Kw_end},
    {"true", TokKind::Kw_true},
    {"false", TokKind::Kw_false},
    {"pure", TokKind::Kw_pure},
    {"forall", TokKind::Kw_forall},
    {"overload", TokKind::Kw_overload},
    {"type", TokKind::Kw_type},
    {"struct", TokKind::Kw_struct},
    {"union", TokKind::Kw_union},
    {"enum", TokKind::Kw_enum},
    {"register", TokKind::Kw_register},
    {"scattered", TokKind::Kw_scattered},
    {"clause", TokKind::Kw_clause},
    {"throw", TokKind::Kw_throw},
    {"try", TokKind::Kw_try},
    {"catch", TokKind::Kw_catch},
    {"assert", TokKind::Kw_assert},
    {"return", TokKind::Kw_return},
    {"foreach", TokKind::Kw_foreach},
    {"while", TokKind::Kw_while},
    {"until", TokKind::Kw_until},
    {"repeat", TokKind::Kw_repeat},
    {"do", TokKind::Kw_do},
    {"to", TokKind::Kw_to},
    {"from", TokKind::Kw_from},
    {"by", TokKind::Kw_by},
    {"implicit", TokKind::Kw_implicit},
    {"constraint", TokKind::Kw_constraint},
    {"mapping", TokKind::Kw_mapping},
    {"bitfield", TokKind::Kw_bitfield},
    {"infix", TokKind::Kw_infix},
    {"infixl", TokKind::Kw_infixl},
    {"infixr", TokKind::Kw_infixr},
    {"operator", TokKind::Kw_operator},
    {"as", TokKind::Kw_as},
    {"var", TokKind::Kw_var},
    {"ref", TokKind::Kw_ref},
    {"and", TokKind::Kw_and},
    {"newtype", TokKind::Kw_newtype},
    {"config", TokKind::Kw_config},
};

class Lexer {
public:
  Lexer(const std::string &src, u32 file_id, Interner &interner,
        DiagEngine &diag)
      : src_(src), file_(file_id), interner_(interner), diag_(diag) {}

  std::vector<Token> run() {
    build_kw_map();
    while (cur_ < src_.size()) {
      skip_ws_and_comments();
      if (cur_ >= src_.size())
        break;
      tok_start_ = cur_;
      lex_one();
    }
    Token eof;
    eof.kind = TokKind::Eof;
    eof.loc = SourceLoc::make(file_, src_.size());
    out_.push_back(eof);
    return std::move(out_);
  }

private:
  const std::string &src_;
  u32 file_;
  Interner &interner_;
  DiagEngine &diag_;
  size_t cur_ = 0;
  size_t tok_start_ = 0;
  std::vector<Token> out_;
  std::unordered_map<std::string_view, TokKind> kw_map_;

  void build_kw_map() {
    for (auto &k : kKeywords)
      kw_map_[k.name] = k.kind;
  }

  char peek(size_t n = 0) const {
    return cur_ + n < src_.size() ? src_[cur_ + n] : 0;
  }

  void skip_ws_and_comments() {
    while (cur_ < src_.size()) {
      char c = src_[cur_];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        cur_++;
      } else if (c == '/' && peek(1) == '/') {
        // Line comment
        while (cur_ < src_.size() && src_[cur_] != '\n')
          cur_++;
      } else if (c == '/' && peek(1) == '*') {
        // Block comment, supports nesting
        size_t comment_start = cur_;
        cur_ += 2;
        int depth = 1;
        while (cur_ < src_.size() && depth > 0) {
          if (src_[cur_] == '/' && peek(1) == '*') {
            cur_ += 2;
            depth++;
          } else if (src_[cur_] == '*' && peek(1) == '/') {
            cur_ += 2;
            depth--;
          } else {
            cur_++;
          }
        }
        if (depth > 0)
          diag_.error(SourceLoc::make(file_, comment_start),
                      "unterminated block comment");
      } else {
        break;
      }
    }
  }

  void emit(TokKind k, Symbol val = {}) {
    Token t;
    t.kind = k;
    t.loc = SourceLoc::make(file_, tok_start_);
    t.value = val;
    out_.push_back(t);
  }

  bool match(char c) {
    if (peek() == c) {
      cur_++;
      return true;
    }
    return false;
  }

  // If the next two characters are `_s` or `_u`, consume both and emit
  // `s_kind` (for `_s`) or `u_kind` (for `_u`). Used by the `<`/`<=`/
  // `>`/`>=` lexer paths to recognise the signed/unsigned variants
  // (`<_s`, `<=_s`, `<_u`, etc.) without four copies of the same probe.
  bool try_signed_unsigned_suffix(TokKind s_kind, TokKind u_kind) {
    if (peek() == '_' && (peek(1) == 's' || peek(1) == 'u')) {
      char u = peek(1);
      cur_ += 2;
      emit(u == 's' ? s_kind : u_kind);
      return true;
    }
    return false;
  }

  // Advance cur_ while the supplied predicate accepts the current
  // character. Used by every multi-character token-body scanner
  // (identifiers, type vars, numbers, hex/bin literals, $-directives).
  template <class Pred> void consume_while(Pred pred) {
    while (cur_ < src_.size() && pred(src_[cur_]))
      cur_++;
  }

  // Source text of the token currently being scanned (tok_start_..cur_).
  // Saves five copies of the &src_[tok_start_] / cur_ - tok_start_ pair
  // across the identifier / typevar / number / directive scanners.
  std::string_view current_lexeme() const {
    return std::string_view(&src_[tok_start_], cur_ - tok_start_);
  }

  void lex_one() {
    char c = src_[cur_];
    // Identifier / keyword.
    if (is_alpha(c) || c == '_') {
      cur_++;
      consume_while([](char d) {
        return is_alnum(d) || d == '_' || d == '\'' || d == '#' || d == '?';
      });
      std::string_view name = current_lexeme();
      if (name == "_") {
        emit(TokKind::Underscore);
        return;
      }
      auto it = kw_map_.find(name);
      if (it != kw_map_.end()) {
        emit(it->second);
      } else {
        emit(TokKind::Ident, interner_.intern(name));
      }
      return;
    }
    // Type variable: 'name
    if (c == '\'') {
      cur_++;
      consume_while([](char d) { return is_alnum(d) || d == '_'; });
      emit(TokKind::TypeVar, interner_.intern(current_lexeme()));
      return;
    }
    // Numeric literal.
    if (is_digit(c)) {
      // Hex/bin literals start with 0x / 0b → BitsLit-style.
      if (c == '0' && (peek(1) == 'x' || peek(1) == 'X' || peek(1) == 'b' ||
                       peek(1) == 'B')) {
        cur_ += 2;
        consume_while([](char d) { return is_xdigit(d) || d == '_'; });
        emit(TokKind::BitsLit, interner_.intern(current_lexeme()));
        return;
      }
      consume_while([](char d) { return is_digit(d) || d == '_'; });
      emit(TokKind::IntLit, interner_.intern(current_lexeme()));
      return;
    }
    // String literal.
    if (c == '"') {
      cur_++;
      std::string buf;
      while (cur_ < src_.size() && src_[cur_] != '"') {
        char d = src_[cur_];
        if (d == '\\' && cur_ + 1 < src_.size()) {
          char e = src_[cur_ + 1];
          switch (e) {
          case 'n':
            buf.push_back('\n');
            break;
          case 't':
            buf.push_back('\t');
            break;
          case 'r':
            buf.push_back('\r');
            break;
          case '\\':
            buf.push_back('\\');
            break;
          case '"':
            buf.push_back('"');
            break;
          case '0':
            buf.push_back('\0');
            break;
          default:
            buf.push_back(e);
            break;
          }
          cur_ += 2;
        } else {
          buf.push_back(d);
          cur_++;
        }
      }
      if (cur_ < src_.size())
        cur_++; // closing "
      else
        diag_.error(SourceLoc::make(file_, tok_start_),
                    "unterminated string literal");
      emit(TokKind::StringLit, interner_.intern(buf));
      return;
    }
    // $-directives.
    if (c == '$') {
      cur_++;
      // $[...] attribute annotations — skip the entire bracketed content.
      if (cur_ < src_.size() && src_[cur_] == '[') {
        cur_++; // skip [
        int depth = 1;
        while (cur_ < src_.size() && depth > 0) {
          if (src_[cur_] == '[')
            depth++;
          else if (src_[cur_] == ']')
            depth--;
          if (depth > 0)
            cur_++;
        }
        if (cur_ < src_.size())
          cur_++; // skip closing ]
        // Don't emit any token — attribute is silently skipped.
        return;
      }
      consume_while([](char d) { return is_alnum(d) || d == '_'; });
      std::string_view name = current_lexeme();
      for (const auto &dir : kDirectives) {
        if (name == dir.name) {
          emit(dir.kind);
          return;
        }
      }
      emit(TokKind::Hash, interner_.intern(name));
      return;
    }
    // Punctuation.
    cur_++;
    switch (c) {
    case '(':
      emit(TokKind::LParen);
      return;
    case ')':
      emit(TokKind::RParen);
      return;
    case '{':
      emit(TokKind::LBrace);
      return;
    case '}':
      emit(TokKind::RBrace);
      return;
    case '[':
      emit(TokKind::LBracket);
      return;
    case ']':
      emit(TokKind::RBracket);
      return;
    case ',':
      emit(TokKind::Comma);
      return;
    case ';':
      emit(TokKind::Semicolon);
      return;
    case '.':
      emit(TokKind::Dot);
      return;
    case '@':
      emit(TokKind::At);
      return;
    case '?':
      emit(TokKind::Question);
      return;
    case '~':
      emit(TokKind::Tilde);
      return;
    case ':':
      if (match(':'))
        emit(TokKind::ColonColon);
      else
        emit(TokKind::Colon);
      return;
    case '-':
      if (match('>'))
        emit(TokKind::Arrow);
      else
        emit(TokKind::Minus);
      return;
    case '=':
      if (match('=')) {
        if (match('>'))
          emit(TokKind::Implies); // ==>
        else
          emit(TokKind::EqualEqual);
      } else if (match('>'))
        emit(TokKind::FatArrow);
      else
        emit(TokKind::Equal);
      return;
    case '!':
      if (match('='))
        emit(TokKind::BangEqual);
      else
        emit(TokKind::Bang);
      return;
    case '<':
      if (match('=')) {
        // <= or <=_s or <=_u
        if (!try_signed_unsigned_suffix(TokKind::LeSigned, TokKind::LeUnsigned))
          emit(TokKind::Le);
      } else if (match('<')) {
        if (match('<'))
          emit(TokKind::RotateL); // <<<
        else
          emit(TokKind::ShiftL);
      } else if (match('-') && match('>')) {
        emit(TokKind::BiArrow);
      } else if (!try_signed_unsigned_suffix(TokKind::LtSigned,
                                             TokKind::LtUnsigned)) {
        emit(TokKind::Lt);
      }
      return;
    case '>':
      if (match('=')) {
        if (!try_signed_unsigned_suffix(TokKind::GeSigned, TokKind::GeUnsigned))
          emit(TokKind::Ge);
      } else if (match('>')) {
        if (match('>'))
          emit(TokKind::AShiftR);
        else
          emit(TokKind::ShiftR);
      } else if (!try_signed_unsigned_suffix(TokKind::GtSigned,
                                             TokKind::GtUnsigned)) {
        emit(TokKind::Gt);
      }
      return;
    case '+':
      emit(TokKind::Plus);
      return;
    case '*':
      emit(TokKind::Star);
      return;
    case '/':
      emit(TokKind::Slash);
      return;
    case '%':
      emit(TokKind::Percent);
      return;
    case '&':
      if (match('&'))
        emit(TokKind::AmpAmp);
      else
        emit(TokKind::Amp);
      return;
    case '|':
      if (match('|'))
        emit(TokKind::PipePipe);
      else
        emit(TokKind::Pipe);
      return;
    case '^':
      emit(TokKind::Caret);
      return;
    case '`':
      // Backtick: used in some Sail dialects for quasiquotation.
      // For now, skip it as an ignored character.
      return;
    default:
      diag_.error(SourceLoc::make(file_, tok_start_),
                  "unexpected character: {}", c);
      return;
    }
  }
};

} // namespace

std::vector<Token> lex_file(const SourceManager &sm, u32 file_id,
                            Interner &interner, DiagEngine &diag) {
  Lexer lex(sm.text(file_id), file_id, interner, diag);
  return lex.run();
}

} // namespace sail
