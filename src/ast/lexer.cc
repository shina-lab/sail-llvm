#include "ast/lexer.h"

#include <cctype>
#include <cstring>
#include <string_view>
#include <unordered_map>

namespace sail {

const char *tok_kind_name(TokKind k) {
  switch (k) {
#define K(x) case TokKind::x: return #x;
    K(Eof) K(IntLit) K(StringLit) K(BitsLit) K(Ident) K(TypeVar)
    K(Kw_default) K(Kw_Order) K(Kw_dec) K(Kw_inc) K(Kw_function) K(Kw_val)
    K(Kw_let) K(Kw_in) K(Kw_if) K(Kw_then) K(Kw_else) K(Kw_match) K(Kw_end)
    K(Kw_unit) K(Kw_bool) K(Kw_int) K(Kw_string) K(Kw_bits) K(Kw_true)
    K(Kw_false) K(Kw_pure) K(Kw_forall) K(Kw_overload) K(Kw_type) K(Kw_struct)
    K(Kw_union) K(Kw_enum) K(Kw_register) K(Kw_scattered) K(Kw_clause)
    K(Kw_throw) K(Kw_try) K(Kw_catch) K(Kw_assert) K(Kw_return) K(Kw_foreach)
    K(Kw_while) K(Kw_until) K(Kw_repeat) K(Kw_do) K(Kw_to) K(Kw_from) K(Kw_by)
    K(Kw_implicit) K(Kw_constraint) K(Kw_mapping) K(Kw_bitfield) K(Kw_infix)
    K(Kw_infixl) K(Kw_infixr) K(Kw_operator) K(Kw_as) K(Kw_var) K(Kw_ref)
    K(Kw_and)
    K(LParen) K(RParen) K(LBrace) K(RBrace) K(LBracket) K(RBracket) K(Comma)
    K(Semicolon) K(Colon) K(ColonColon) K(Dot) K(At) K(Arrow) K(FatArrow)
    K(BiArrow) K(Equal) K(EqualEqual) K(Bang) K(BangEqual) K(Lt) K(Le) K(Gt)
    K(Ge) K(ShiftL) K(ShiftR) K(AShiftR) K(LtSigned) K(LeSigned) K(GtSigned) K(GeSigned)
    K(LtUnsigned) K(LeUnsigned) K(GtUnsigned) K(GeUnsigned)
    K(Plus) K(Minus) K(Star) K(Slash) K(Percent) K(Amp) K(AmpAmp)
    K(Pipe) K(PipePipe) K(Caret) K(Tilde) K(Question) K(Hash) K(HashInclude)
    K(HashIfdef) K(HashEndif) K(HashElse) K(HashOption) K(Underscore)
    K(InfixOp)
#undef K
  }
  return "?";
}

namespace {

struct KwEntry {
  std::string_view name;
  TokKind kind;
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
};

class Lexer {
public:
  Lexer(const std::string &src, uint32_t file_id, Interner &interner,
        DiagEngine &diag)
      : src_(src), file_(file_id), interner_(interner), diag_(diag) {}

  std::vector<Token> run() {
    build_kw_map();
    while (cur_ < src_.size()) {
      skip_ws_and_comments();
      if (cur_ >= src_.size()) break;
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
  uint32_t file_;
  Interner &interner_;
  DiagEngine &diag_;
  size_t cur_ = 0;
  size_t tok_start_ = 0;
  std::vector<Token> out_;
  std::unordered_map<std::string_view, TokKind> kw_map_;

  void build_kw_map() {
    for (auto &k : kKeywords) kw_map_[k.name] = k.kind;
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
        while (cur_ < src_.size() && src_[cur_] != '\n') cur_++;
      } else if (c == '/' && peek(1) == '*') {
        // Block comment, supports nesting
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
      } else {
        break;
      }
    }
  }

  void emit(TokKind k, Symbol val = {}) {
    Token t;
    t.kind = k;
    t.loc = SourceLoc::make(file_, tok_start_);
    t.length = uint32_t(cur_ - tok_start_);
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

  void lex_one() {
    char c = src_[cur_];
    // Identifier / keyword.
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      cur_++;
      while (cur_ < src_.size()) {
        char d = src_[cur_];
        if (std::isalnum(static_cast<unsigned char>(d)) || d == '_' ||
            d == '\'' || d == '#' || d == '?') {
          cur_++;
        } else {
          break;
        }
      }
      std::string_view name(&src_[tok_start_], cur_ - tok_start_);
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
      while (cur_ < src_.size()) {
        char d = src_[cur_];
        if (std::isalnum(static_cast<unsigned char>(d)) || d == '_') {
          cur_++;
        } else {
          break;
        }
      }
      std::string_view name(&src_[tok_start_], cur_ - tok_start_);
      emit(TokKind::TypeVar, interner_.intern(name));
      return;
    }
    // Numeric literal.
    if (std::isdigit(static_cast<unsigned char>(c))) {
      // Hex/bin literals start with 0x / 0b → BitsLit-style.
      if (c == '0' && (peek(1) == 'x' || peek(1) == 'X' ||
                        peek(1) == 'b' || peek(1) == 'B')) {
        cur_ += 2;
        while (cur_ < src_.size()) {
          char d = src_[cur_];
          if (std::isxdigit(static_cast<unsigned char>(d)) || d == '_') {
            cur_++;
          } else {
            break;
          }
        }
        std::string_view name(&src_[tok_start_], cur_ - tok_start_);
        emit(TokKind::BitsLit, interner_.intern(name));
        return;
      }
      while (cur_ < src_.size()) {
        char d = src_[cur_];
        if (std::isdigit(static_cast<unsigned char>(d)) || d == '_') {
          cur_++;
        } else {
          break;
        }
      }
      std::string_view name(&src_[tok_start_], cur_ - tok_start_);
      emit(TokKind::IntLit, interner_.intern(name));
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
            case 'n': buf.push_back('\n'); break;
            case 't': buf.push_back('\t'); break;
            case 'r': buf.push_back('\r'); break;
            case '\\': buf.push_back('\\'); break;
            case '"': buf.push_back('"'); break;
            case '0': buf.push_back('\0'); break;
            default: buf.push_back(e); break;
          }
          cur_ += 2;
        } else {
          buf.push_back(d);
          cur_++;
        }
      }
      if (cur_ < src_.size()) cur_++;  // closing "
      emit(TokKind::StringLit, interner_.intern(buf));
      return;
    }
    // $-directives.
    if (c == '$') {
      cur_++;
      while (cur_ < src_.size() &&
             (std::isalnum(static_cast<unsigned char>(src_[cur_])) ||
              src_[cur_] == '_')) {
        cur_++;
      }
      std::string_view name(&src_[tok_start_], cur_ - tok_start_);
      if (name == "$include")
        emit(TokKind::HashInclude);
      else if (name == "$ifdef")
        emit(TokKind::HashIfdef);
      else if (name == "$endif")
        emit(TokKind::HashEndif);
      else if (name == "$else")
        emit(TokKind::HashElse);
      else if (name == "$option")
        emit(TokKind::HashOption);
      else
        emit(TokKind::Hash, interner_.intern(name));
      return;
    }
    // Punctuation.
    cur_++;
    switch (c) {
      case '(': emit(TokKind::LParen); return;
      case ')': emit(TokKind::RParen); return;
      case '{': emit(TokKind::LBrace); return;
      case '}': emit(TokKind::RBrace); return;
      case '[': emit(TokKind::LBracket); return;
      case ']': emit(TokKind::RBracket); return;
      case ',': emit(TokKind::Comma); return;
      case ';': emit(TokKind::Semicolon); return;
      case '.': emit(TokKind::Dot); return;
      case '@': emit(TokKind::At); return;
      case '?': emit(TokKind::Question); return;
      case '~': emit(TokKind::Tilde); return;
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
        if (match('='))
          emit(TokKind::EqualEqual);
        else if (match('>'))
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
          if (peek() == '_' && (peek(1) == 's' || peek(1) == 'u')) {
            char u = peek(1);
            cur_ += 2;
            emit(u == 's' ? TokKind::LeSigned : TokKind::LeUnsigned);
          } else {
            emit(TokKind::Le);
          }
        } else if (match('<')) {
          emit(TokKind::ShiftL);
        } else if (match('-') && match('>')) {
          emit(TokKind::BiArrow);
        } else if (peek() == '_' && (peek(1) == 's' || peek(1) == 'u')) {
          char u = peek(1);
          cur_ += 2;
          emit(u == 's' ? TokKind::LtSigned : TokKind::LtUnsigned);
        } else {
          emit(TokKind::Lt);
        }
        return;
      case '>':
        if (match('=')) {
          if (peek() == '_' && (peek(1) == 's' || peek(1) == 'u')) {
            char u = peek(1);
            cur_ += 2;
            emit(u == 's' ? TokKind::GeSigned : TokKind::GeUnsigned);
          } else {
            emit(TokKind::Ge);
          }
        } else if (match('>')) {
          if (match('>')) {
            emit(TokKind::AShiftR);
          } else {
            emit(TokKind::ShiftR);
          }
        } else if (peek() == '_' && (peek(1) == 's' || peek(1) == 'u')) {
          char u = peek(1);
          cur_ += 2;
          emit(u == 's' ? TokKind::GtSigned : TokKind::GtUnsigned);
        } else {
          emit(TokKind::Gt);
        }
        return;
      case '+': emit(TokKind::Plus); return;
      case '*': emit(TokKind::Star); return;
      case '/': emit(TokKind::Slash); return;
      case '%': emit(TokKind::Percent); return;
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
      case '^': emit(TokKind::Caret); return;
      default:
        diag_.error(SourceLoc::make(file_, tok_start_),
                    std::string("unexpected character: ") + c);
        return;
    }
  }
};

}  // namespace

std::vector<Token> lex_file(const SourceManager &sm, uint32_t file_id,
                            Interner &interner, DiagEngine &diag) {
  Lexer lex(sm.text(file_id), file_id, interner, diag);
  return lex.run();
}

}  // namespace sail
