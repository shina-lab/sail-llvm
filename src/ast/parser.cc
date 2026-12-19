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

#include <cstdlib>
#include <string>
#include <unordered_set>
#include <vector>

#include "support/edit_distance.h"

namespace sail {

namespace {

class Parser {
public:
  Parser(const std::vector<Token> &tokens, u32 file_id, Arena &arena,
         Interner &interner, DiagEngine &diag)
      : toks_(tokens), file_id_(file_id), arena_(arena), interner_(interner),
        diag_(diag) {}

  File parse() {
    std::vector<Decl *> decls;
    while (!at(TokKind::Eof)) {
      Decl *d = parse_decl();
      if (d)
        decls.push_back(d);
      else if (!at(TokKind::Eof))
        advance(); // recover
      // Drain any side-channel decls a previous call (e.g. parse_mapping
      // synthesizing a `_backwards` companion) queued up.
      for (Decl *extra : pending_decls_)
        if (extra)
          decls.push_back(extra);
      pending_decls_.clear();
    }
    File f;
    f.file_id = file_id_;
    f.n_decls = u32(decls.size());
    f.decls = arena_.copy_vec(decls);
    return f;
  }

private:
  const std::vector<Token> &toks_;
  u32 file_id_;
  Arena &arena_;
  Interner &interner_;
  DiagEngine &diag_;
  size_t pos_ = 0;
  // Preprocessor symbol table for $define/$ifdef/$ifndef.
  // Shared across all files in the same compilation unit via
  // the static member.
  static inline std::unordered_set<u32> pp_defines_;
  // Side channel for parsers that produce more than one Decl per call
  // (parse_mapping synthesises both a forward and a backwards FunDef).
  std::vector<Decl *> pending_decls_;
  // Temporary: forall Set constraints parsed by parse_type_scheme,
  // consumed by parse_val_spec to stamp on the Decl.
  std::unordered_map<u32, std::vector<i64>> forall_sets_;

  // ---- Token helpers ----
  const Token &peek(size_t n = 0) const { return toks_[pos_ + n]; }
  bool at(TokKind k) const { return peek().kind == k; }

  const Token &advance() {
    const Token &t = toks_[pos_];
    if (pos_ + 1 < toks_.size())
      pos_++;
    return t;
  }

  bool consume(TokKind k) {
    if (at(k)) {
      advance();
      return true;
    }
    return false;
  }

  // Sail has a handful of contextual keywords (`with`, `downto`,
  // `effect`, `internal_plet`) that the lexer emits as plain Ident
  // tokens. Both helpers compare the current Ident token's spelling to
  // `kw`; `consume_contextual_kw` also advances past the token on a
  // match. They replace the
  //   at(TokKind::Ident) && interner_.str(peek().value) == "<word>"
  // pattern that used to spell each contextual-keyword check inline.
  bool at_contextual_kw(std::string_view kw) const {
    return at(TokKind::Ident) && interner_.str(peek().value) == kw;
  }

  bool consume_contextual_kw(std::string_view kw) {
    if (!at_contextual_kw(kw))
      return false;
    advance();
    return true;
  }

  bool expect(TokKind k) {
    if (consume(k))
      return true;
    diag_.error(peek().loc, "expected '{}', got '{}'", tok_kind_str(k),
                tok_kind_str(peek().kind));
    return false;
  }

  // Like expect() but includes context about where the token was
  // expected, e.g. "expected ';' after statement".
  bool expect_ctx(TokKind k, const char *ctx) {
    if (consume(k))
      return true;
    diag_.error(peek().loc, "expected '{}' {}, got '{}'", tok_kind_str(k),
                ctx, tok_kind_str(peek().kind));
    return false;
  }

  SourceRange range_from(SourceLoc start) {
    return SourceRange{start, peek().loc};
  }

  // Allocate a fresh Expr with its `kind` field set. Most expression
  // builders in this file allocate an Expr and immediately assign its
  // kind, so wrapping the pair removes a line at every site.
  Expr *make_expr(ExprKind k) {
    Expr *e = arena_.make<Expr>();
    e->kind = k;
    return e;
  }

  // Same idea for Pattern nodes.
  Pattern *make_pattern(PatKind k) {
    Pattern *p = arena_.make<Pattern>();
    p->kind = k;
    return p;
  }

  // Build a TypeNodeKind::Fn with a single argument type and the given
  // result type. Used by parse_type_arrow (for the surface `A -> B`)
  // and parse_val (for the `LhsTy <-> RhsTy` mapping form). The
  // returned node's source range is borrowed from `arg`.
  TypeNode *make_fn_type_node(TypeNode *arg, TypeNode *result) {
    TypeNode *fn = arena_.make<TypeNode>();
    fn->kind = TypeNodeKind::Fn;
    fn->n_children = 1;
    fn->children = arena_.make<TypeNode *>(arg);
    fn->result = result;
    fn->range = arg->range;
    return fn;
  }

  // Build a Constructor pattern with the given callee name and child
  // patterns, arena-copying the child list. Used by `::` cons-pattern
  // lowering and by list-literal pattern desugaring.
  Pattern *make_ctor_pattern(Symbol name, std::initializer_list<Pattern *> kids,
                             SourceRange range) {
    Pattern *p = make_pattern(PatKind::Constructor);
    p->name = name;
    p->n_children = u32(kids.size());
    p->children = arena_.copy_array(kids.begin(), kids.size());
    p->range = range;
    return p;
  }

  // Same idea for top-level Decl nodes.
  Decl *make_decl(DeclKind k) {
    Decl *d = arena_.make<Decl>();
    d->kind = k;
    return d;
  }

  // Parse the body of a `let pat = value in body` form. Caller has
  // already consumed the leading `let` (or `internal_plet`) keyword
  // and supplies the source-range start so the resulting Let node
  // covers the whole form. Used by both spellings in parse_expr_primary.
  Expr *parse_let_in_body(SourceLoc start) {
    Pattern *p = parse_pattern();
    expect(TokKind::Equal);
    Expr *value = parse_expr();
    expect(TokKind::Kw_in);
    Expr *body = parse_expr();
    Expr *e = make_expr(ExprKind::Let);
    e->pat = p;
    e->value = value;
    e->body = body;
    e->range = range_from(start);
    return e;
  }

  // Parse the current IntLit token's lexeme as a signed 128-bit value
  // (in the given base) and advance past it. Caller must already have
  // verified at(TokKind::IntLit).
  __int128 consume_int_lit_value(int base = 10) {
    std::string text(interner_.str(peek().value));
    advance();
    // Parse into __int128 directly so literals in [INT64_MAX+1, 2^127)
    // — like the 2^63 magnitude of INT64_MIN's absolute value — round-
    // trip correctly. strtoll saturated those to INT64_MAX, so
    // `-9223372036854775808` parsed as `-9223372036854775807`.
    // Mirrors strtoll's rules for base 0 (0x -> hex, 0 -> octal, else
    // decimal) so bitfield indices that depend on auto-detect still work.
    size_t i = 0;
    size_t n = text.size();
    if (base == 0) {
      if (n >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        i = 2;
      } else if (n >= 1 && text[0] == '0') {
        base = 8;
        i = 1;
      } else {
        base = 10;
      }
    } else if (base == 16 && n >= 2 && text[0] == '0' &&
               (text[1] == 'x' || text[1] == 'X')) {
      i = 2;
    }
    unsigned __int128 v = 0;
    for (; i < n; i++) {
      char c = text[i];
      if (c == '_') continue;
      int d;
      if (c >= '0' && c <= '9') d = c - '0';
      else if (c >= 'a' && c <= 'f') d = 10 + c - 'a';
      else if (c >= 'A' && c <= 'F') d = 10 + c - 'A';
      else break;
      if (d >= base) break;
      v = v * (unsigned __int128)base + (unsigned __int128)d;
    }
    return (__int128)v;
  }

  // Expect an Ident token at the current position, consume it, and
  // return its Symbol. On mismatch, emit a "expected <what> name"
  // diagnostic and return an invalid Symbol so the caller can bail.
  // Used by every parse_<decl> entry that requires a bare name token.
  Symbol expect_decl_name(const char *what) {
    if (!at(TokKind::Ident)) {
      diag_.error(peek().loc, "expected {} name", what);
      return Symbol{};
    }
    Symbol s = peek().value;
    advance();
    return s;
  }

  // Build a Call expression with the given callee name and arguments,
  // arena-copying the argument list. Used by binop / unary lowering,
  // list-literal Cons chains, and the assert / postfix-call sites.
  Expr *make_call(Symbol callee, const std::vector<Expr *> &args,
                  SourceRange range) {
    Expr *call = make_expr(ExprKind::Call);
    call->name = callee;
    call->n_children = u32(args.size());
    call->children = arena_.copy_vec(args);
    call->range = range;
    return call;
  }

  Expr *make_call(Symbol callee, std::initializer_list<Expr *> args,
                  SourceRange range) {
    return make_call(callee, std::vector<Expr *>(args), range);
  }

  // Parse a brace-delimited list of `field = expr` pairs, used by both
  // `struct { ... }` literals and `{ base with ... }` updates. The
  // caller has already consumed the opening LBrace; this helper consumes
  // the matching RBrace. A trailing comma is tolerated.
  std::vector<StructFieldInit> parse_struct_field_inits() {
    std::vector<StructFieldInit> fields;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      if (!at(TokKind::Ident)) {
        diag_.error(peek().loc, "expected field name");
        advance();
        continue;
      }
      StructFieldInit f;
      f.name = peek().value;
      advance();
      expect(TokKind::Equal);
      f.value = parse_expr();
      fields.push_back(f);
      if (!consume(TokKind::Comma))
        break;
    }
    expect(TokKind::RBrace);
    return fields;
  }

  // Parse the brace-delimited arm list shared by `match` and `try /
  // catch`: `{ pat [if guard] => body, pat => body, ... }`. Caller has
  // not yet consumed the LBrace; this helper expects and consumes both
  // braces. A trailing comma is tolerated.
  std::vector<MatchArm> parse_match_arms() {
    expect(TokKind::LBrace);
    std::vector<MatchArm> arms;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      MatchArm a;
      a.pat = parse_pattern();
      // Or-pattern alternatives: `p1 | p2 | p3 => body`. Gather every
      // pipe-separated alternative into a single PatKind::Or pattern.
      // The IR builder ORs each child's test_pattern result, so the
      // arm fires if any alternative matches. Variable bindings inside
      // alternatives are best-effort (the first child is the only one
      // bind_pattern_locals walks).
      if (at(TokKind::Pipe)) {
        std::vector<Pattern *> alts;
        alts.push_back(a.pat);
        while (consume(TokKind::Pipe)) {
          alts.push_back(parse_pattern());
        }
        Pattern *or_pat = make_pattern(PatKind::Or);
        or_pat->n_children = u32(alts.size());
        or_pat->children = arena_.copy_vec(alts);
        a.pat = or_pat;
      }
      if (consume(TokKind::Kw_if))
        a.guard = parse_expr();
      expect_ctx(TokKind::FatArrow, "in match arm");
      a.body = parse_expr();
      arms.push_back(a);
      if (!consume(TokKind::Comma))
        break;
    }
    expect_ctx(TokKind::RBrace, "to close match");
    return arms;
  }

  // Parse a comma-separated list of elements terminated by `close`. The
  // caller has already consumed the opening bracket; this helper consumes
  // the matching `close`. An empty list (immediate `close`) is fine.
  // `parse_elem` is a pointer to a member parse function so call sites
  // can pass `&Parser::parse_pattern` directly without a lambda. Used by
  // every parenthesised / bracketed list of typed children — call args,
  // tuple expressions, vector literals, constructor / tuple patterns,
  // type-application arguments — that share the
  //   if (!at(close)) { push parse(); while (Comma) push parse(); }
  // shape inline.
  template <class T>
  std::vector<T *> parse_comma_list(TokKind close, T *(Parser::*parse_elem)()) {
    std::vector<T *> elems;
    if (!at(close)) {
      elems.push_back((this->*parse_elem)());
      while (consume(TokKind::Comma)) {
        if (at(close))
          break; // trailing comma
        elems.push_back((this->*parse_elem)());
      }
    }
    expect(close);
    return elems;
  }

  // Drain tokens until the matching close, tracking nesting of all
  // bracket pairs (`()`, `[]`, `{}`). The opening bracket must already
  // have been consumed by the caller; the matching `close` is consumed
  // before returning. Used by every "Phase 2: skip the body" site.
  void drain_to_close(TokKind close) {
    int depth = 1;
    while (!at(TokKind::Eof) && depth > 0) {
      if (at(TokKind::LParen) || at(TokKind::LBrace) || at(TokKind::LBracket)) {
        depth++;
      } else if (at(TokKind::RParen) || at(TokKind::RBrace) ||
                 at(TokKind::RBracket)) {
        depth--;
        if (depth == 0)
          break;
      }
      advance();
    }
    expect(close);
  }

  // If the next token is '(', advance past it and every token up to
  // the matching ')'. Used by decl heads (struct / union / scattered)
  // to drop a type-parameter or kind-constraint list whose contents we
  // don't yet model.
  void skip_paren_group() {
    if (consume(TokKind::LParen))
      drain_to_close(TokKind::RParen);
  }

  // Advance past bracket-balanced tokens, tracking `()`, `[]`, and `{}`
  // depth. At each token, if `depth == 0` and `stop()` returns true,
  // return without consuming it. If `stop_on_unbalanced_close` is true,
  // also return (without consuming) on a closing bracket at depth 0 —
  // used when scanning inside an already-open region. Otherwise, stray
  // closes at depth 0 are skipped over (used when resynchronising to
  // the next top-level declaration).
  template <typename F>
  void skip_balanced_until(F stop, bool stop_on_unbalanced_close) {
    int depth = 0;
    while (!at(TokKind::Eof)) {
      if (depth == 0 && stop())
        return;
      if (at(TokKind::LParen) || at(TokKind::LBrace) || at(TokKind::LBracket)) {
        depth++;
      } else if (at(TokKind::RParen) || at(TokKind::RBrace) ||
                 at(TokKind::RBracket)) {
        if (depth > 0)
          depth--;
        else if (stop_on_unbalanced_close)
          return;
      }
      advance();
    }
  }

  // ---- Top-level decl ----
  // Handle the conditional-compilation triplet `$ifdef NAME ... $else
  // ... $endif`. We don't have a -D symbol table, so every $ifdef is
  // treated as defined: the if-branch is left in place and parsed
  // normally by subsequent parse_decl calls, while any $else branch is
  // skipped token-by-token until its matching $endif. Stray $else /
  // $endif at top level are consumed as no-ops so files that close an
  // outer block at the top level keep parsing.
  Decl *parse_ifdef_directive() {
    // $define NAME — add to preprocessor symbol table.
    if (consume(TokKind::HashDefine)) {
      if (at(TokKind::Ident)) {
        pp_defines_.insert(peek().value.id);
        advance();
      }
      return make_decl(DeclKind::Pragma);
    }
    // $ifdef NAME / $ifndef NAME — conditional compilation.
    bool is_ifndef = at(TokKind::HashIfndef);
    if (consume(TokKind::HashIfdef) || consume(TokKind::HashIfndef)) {
      bool is_defined = false;
      if (at(TokKind::Ident)) {
        is_defined = pp_defines_.contains(peek().value.id);
        advance();
      }
      // For $ifdef: take if-branch when defined.
      // For $ifndef: take if-branch when NOT defined.
      bool take_if_branch = is_ifndef ? !is_defined : is_defined;
      if (take_if_branch) {
        // The if-branch is included as-is. parse_file's main loop will
        // consume the body as ordinary decls until it hits $else or
        // $endif.
        return make_decl(DeclKind::Pragma);
      } else {
        // Skip the if-branch until $else or $endif.
        int depth = 0;
        while (!at(TokKind::Eof)) {
          if (at(TokKind::HashIfdef) || at(TokKind::HashIfndef)) {
            depth++;
            advance();
            continue;
          }
          if (at(TokKind::HashElse) && depth == 0) {
            advance();
            // Now parse the else-branch normally.
            return make_decl(DeclKind::Pragma);
          }
          if (at(TokKind::HashEndif)) {
            if (depth == 0) {
              advance();
              return make_decl(DeclKind::Pragma);
            }
            depth--;
          }
          advance();
        }
        return make_decl(DeclKind::Pragma);
      }
    }
    if (consume(TokKind::HashElse)) {
      // We always took the if-branch, so the else-branch is dead.
      // Skip tokens until we see the matching $endif (or EOF). Track
      // nesting so an inner $ifdef ... $endif inside the else doesn't
      // terminate us early.
      int depth = 0;
      while (!at(TokKind::Eof)) {
        if (at(TokKind::HashIfdef) || at(TokKind::HashIfndef)) {
          depth++;
          advance();
          continue;
        }
        if (at(TokKind::HashEndif)) {
          if (depth == 0) {
            advance();
            break;
          }
          depth--;
          advance();
          continue;
        }
        advance();
      }
      return make_decl(DeclKind::Pragma);
    }
    // Stray $endif at top level: consume and continue.
    if (consume(TokKind::HashEndif)) {
      return make_decl(DeclKind::Pragma);
    }
    // Shouldn't get here, but be defensive.
    advance();
    return nullptr;
  }

  // Capture the loc of the introducing token once and stamp it onto the
  // returned Decl. parse_decl_impl is the original dispatcher; this
  // wrapper exists so every code path through it picks up a loc without
  // having to thread `start` through dozens of parse_* helpers.
  Decl *parse_decl() {
    SourceLoc start = peek().loc;
    Decl *d = parse_decl_impl();
    if (d && !d->loc.valid())
      d->loc = start;
    return d;
  }

  Decl *parse_decl_impl() {
    switch (peek().kind) {
    case TokKind::Kw_default:
      return parse_default();
    case TokKind::Kw_function:
      return parse_function();
    case TokKind::Kw_val:
      return parse_val();
    case TokKind::Kw_let:
      return parse_let_decl();
    case TokKind::Kw_type:
      return parse_type_alias();
    case TokKind::Kw_newtype:
      return parse_newtype();
    case TokKind::Kw_enum:
      return parse_enum();
    case TokKind::Kw_struct:
      return parse_struct();
    case TokKind::Kw_union:
      return parse_union();
    case TokKind::Kw_register:
      return parse_register();
    case TokKind::Kw_overload:
      return parse_overload();
    case TokKind::Kw_scattered:
      return parse_scattered();
    case TokKind::Kw_clause:
      return parse_clause();
    case TokKind::Kw_mapping:
      return parse_mapping();
    case TokKind::Kw_bitfield:
      return parse_bitfield();
    case TokKind::Kw_infix:
    case TokKind::Kw_infixl:
    case TokKind::Kw_infixr:
      return parse_fixity();
    case TokKind::Kw_constraint:
      return parse_constraint_decl();
    case TokKind::HashInclude:
      return parse_include();
    case TokKind::HashOption:
      return parse_option();
    case TokKind::HashDefine:
    case TokKind::HashIfdef:
    case TokKind::HashIfndef:
    case TokKind::HashEndif:
    case TokKind::HashElse:
      return parse_ifdef_directive();
    case TokKind::Kw_pure:
      // `pure val ...` style — skip pure and recurse.
      advance();
      return parse_decl();
    case TokKind::Kw_end: {
      // `end name` marks the end of a scattered declaration. We
      // merge clauses by name regardless of where the block ends,
      // so the marker is purely informational — consume it and
      // emit a no-op Pragma decl.
      advance();
      if (at(TokKind::Ident))
        advance();
      return make_decl(DeclKind::Pragma);
    }
    case TokKind::Hash: {
      // Generic $directive. Handle $iftarget: skip to matching $endif
      // since we're not targeting any proof assistant.
      std::string_view dir = interner_.str(peek().value);
      if (dir == "$iftarget") {
        advance();
        // Skip target name.
        if (at(TokKind::Ident))
          advance();
        // Skip everything until $endif.
        int depth = 1;
        while (!at(TokKind::Eof) && depth > 0) {
          if (at(TokKind::HashIfdef) ||
              (at(TokKind::Hash) &&
               interner_.str(peek().value) == "$iftarget")) {
            depth++;
          } else if (at(TokKind::HashEndif)) {
            depth--;
          }
          advance();
        }
        return make_decl(DeclKind::Pragma);
      }
      // Unknown $directive — skip to next top-level decl.
      advance();
      skip_balanced_until([&] { return at_top_level_decl_start(); },
                          /*stop_on_unbalanced_close=*/false);
      return make_decl(DeclKind::Pragma);
    }
    case TokKind::Ident: {
      // Some Sail decls start with a contextual keyword: `termination_measure`,
      // `private`, etc. Skip the line until the next top-level decl.
      std::string_view n = interner_.str(peek().value);
      if (n == "termination_measure" || n == "private" || n == "public" ||
          n == "outcome" || n == "instantiation" || n == "impl") {
        advance();
        skip_balanced_until([&] { return at_top_level_decl_start(); },
                            /*stop_on_unbalanced_close=*/false);
        return make_decl(DeclKind::Pragma);
      }
      break;
    }
    default:
      break;
    }
    auto b = diag_.error(peek().loc, "expected top-level declaration, got {}",
                         tok_kind_str(peek().kind));
    // When the rejecting token is an Ident, the user might have
    // typo'd a top-level keyword (`funtion` for `function`,
    // `structc` for `struct`, etc.). Run a Levenshtein search
    // against the keyword list and chain a "did you mean?" note
    // when there's a unique close match.
    if (at(TokKind::Ident)) {
      static const char *const kKeywords[] = {
          "default",   "function", "val",        "let",      "type",
          "enum",      "struct",   "union",      "register", "overload",
          "scattered", "clause",   "mapping",    "bitfield", "infix",
          "infixl",    "infixr",   "constraint",
      };
      std::string_view name = interner_.str(peek().value);
      // Synthesize Symbol-id-like ints by interning each keyword and
      // letting nearest_match scan an array of (keyword, id) pairs.
      // The interner is thread-safe and idempotent — re-interning
      // an existing string is cheap and returns the same id.
      std::vector<u32> kw_ids;
      kw_ids.reserve(std::size(kKeywords));
      for (const char *kw : kKeywords)
        kw_ids.push_back(interner_.intern(kw).id);
      u32 hint = nearest_match(
          name, kw_ids.begin(), kw_ids.end(), [](u32 id) { return id; },
          interner_);
      if (hint)
        b.note(peek().loc, "did you mean '{}'?", interner_.str(Symbol{hint}));
    }
    advance();
    return nullptr;
  }

  Decl *parse_type_alias() {
    expect(TokKind::Kw_type);
    Symbol name = expect_decl_name("type");
    if (!name.valid())
      return nullptr;
    // Optional type parameters: `type T('a)`, `type T('a : Type, 'n : Int)`.
    // Capture the parameter names so lower_type_node can substitute App
    // args into the alias body for polymorphic uses like
    //   type MemoryOpResult('a : Type) = result('a, ExceptionType)
    // Kind annotations and other decoration are skipped.
    std::vector<Symbol> type_params;
    if (consume(TokKind::LParen)) {
      while (!at(TokKind::RParen) && !at(TokKind::Eof)) {
        if (at(TokKind::TypeVar)) {
          type_params.push_back(peek().value);
          advance();
          if (consume(TokKind::Colon)) {
            // Kind annotation: `'a : Type`, `'n : Int`. Skip up to the
            // next comma / close paren.
            while (!at(TokKind::Comma) && !at(TokKind::RParen) &&
                   !at(TokKind::Eof))
              advance();
          }
        } else {
          advance();
        }
        if (!consume(TokKind::Comma))
          break;
      }
      expect(TokKind::RParen);
    }
    // Optional constraint after params: `type T('v), constraint('v) = ...`
    // Skip everything between the closing paren and `=`, `:`, or `->`.
    while (at(TokKind::Comma)) {
      advance();
      // Skip constraint application like `is_sv_mode('v)`.
      if (at(TokKind::Ident))
        advance();
      skip_paren_group();
    }
    // Optional kind annotation: `type x : Int = ...` or `type f('v) -> Bool = ...`
    bool has_int_kind = false;
    if (consume(TokKind::Colon) || consume(TokKind::Arrow)) {
      if (at(TokKind::Ident)) {
        std::string_view kind = interner_.str(peek().value);
        if (kind == "Int" || kind == "Bool")
          has_int_kind = true;
        advance();
      }
    }
    expect(TokKind::Equal);
    // Numeric aliases such as `type width = 32` can omit the Int
    // annotation. Parse these like explicit Int and Bool aliases so
    // constant folding can resolve both bits(width) and sizeof(width).
    if (has_int_kind || at(TokKind::IntLit) || at(TokKind::Minus) ||
        at(TokKind::Kw_config) || at(TokKind::Kw_if)) {
      // RHS is either `config path.key`, `2 ^ vlen_exp`,
      // `if cond then 5 else 6`, `'v in {32, 39, 48, 57}`, etc.
      Expr *e = parse_expr();
      // If we stopped at `in` or a comparison, the RHS is a constraint
      // expression — skip the rest.
      if (at(TokKind::Kw_in) || at(TokKind::Gt) || at(TokKind::Lt) ||
          at(TokKind::Ge) || at(TokKind::Le) || at(TokKind::Amp) ||
          at(TokKind::AmpAmp)) {
        skip_balanced_until([&] { return at_top_level_decl_start(); },
                            /*stop_on_unbalanced_close=*/false);
        Decl *d = make_decl(DeclKind::TypeAlias);
        d->name = name;
        d->type = nullptr;
        return d;
      }
      Decl *d = make_decl(DeclKind::TypeAlias);
      d->name = name;
      d->type = nullptr;
      d->expr = e;
      return d;
    }
    // The RHS might be:
    //   - A proper type: `bits(32)`, `int`, `(a, b)`, etc.
    //   - A constraint: `'q > 0 & 'q <= 8` (type constraint abbreviation)
    //   - An existential: `{ 'q, constraint. int('q) }`
    // We attempt to parse as a type; if that fails (constraint forms
    // don't parse as types), skip to the next top-level decl.
    TypeNode *t = parse_type();
    // If parse_type left us at a comparison/constraint operator, the
    // RHS is a constraint expression — skip the rest.
    if (at(TokKind::Gt) || at(TokKind::Lt) || at(TokKind::Ge) ||
        at(TokKind::Le) || at(TokKind::Amp) || at(TokKind::AmpAmp) ||
        at(TokKind::Kw_in)) {
      skip_balanced_until([&] { return at_top_level_decl_start(); },
                          /*stop_on_unbalanced_close=*/false);
      Decl *d = make_decl(DeclKind::TypeAlias);
      d->name = name;
      d->type = nullptr;
      return d;
    }
    Decl *d = make_decl(DeclKind::TypeAlias);
    d->name = name;
    d->type = t;
    if (!type_params.empty()) {
      d->n_type_params = u32(type_params.size());
      d->type_params = arena_.copy_vec(type_params);
    }
    return d;
  }

  // `newtype X = Ctor : T` — single-constructor wrapper type.
  // Desugared into a union with one variant.
  Decl *parse_newtype() {
    expect(TokKind::Kw_newtype);
    Symbol name = expect_decl_name("newtype");
    if (!name.valid())
      return nullptr;
    expect(TokKind::Equal);
    // Ctor : T
    Symbol ctor_name;
    if (at(TokKind::Ident)) {
      ctor_name = peek().value;
      advance();
    }
    expect(TokKind::Colon);
    TypeNode *ty = parse_type();

    // Build a single-variant union.
    auto *var = arena_.make<UnionVariant>();
    var->name = ctor_name;
    var->ty = ty;
    Decl *d = make_decl(DeclKind::UnionDef);
    d->name = name;
    d->n_union_vars = 1;
    d->union_vars = var;
    d->is_newtype = true;
    return d;
  }

  Decl *parse_enum() {
    expect(TokKind::Kw_enum);
    // `enum clause name = Variant` adds a single variant to a
    // pre-declared scattered enum. Same shape as union clause —
    // sema's register_decl appends to any existing EnumInfo.
    bool is_clause = consume(TokKind::Kw_clause);
    Symbol name = expect_decl_name("enum");
    if (!name.valid())
      return nullptr;
    if (is_clause) {
      expect(TokKind::Equal);
      Symbol var_name;
      if (at(TokKind::Ident)) {
        var_name = peek().value;
        advance();
      }
      Decl *d = make_decl(DeclKind::EnumDef);
      d->name = name;
      d->n_enum_vars = 1;
      d->enum_vars = arena_.make<Symbol>(var_name);
      d->is_clause = true;
      return d;
    }
    expect(TokKind::Equal);
    // Two accepted syntaxes:
    //   enum Color = { Red, Green, Blue }    (brace + comma)
    //   enum Color = Red | Green | Blue      (pipe-separated, no braces)
    bool brace_form = consume(TokKind::LBrace);
    std::vector<Symbol> vars;
    if (!brace_form) {
      // Pipe form: <ident> ('|' <ident>)*
      while (at(TokKind::Ident)) {
        vars.push_back(peek().value);
        advance();
        if (!consume(TokKind::Pipe))
          break;
      }
      Decl *d = make_decl(DeclKind::EnumDef);
      d->name = name;
      d->n_enum_vars = u32(vars.size());
      d->enum_vars = arena_.copy_vec(vars);
      return d;
    }
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      if (at(TokKind::Ident)) {
        vars.push_back(peek().value);
        advance();
        // Optional `=> body` clause for enums with constructors? Skip.
        if (consume(TokKind::FatArrow)) {
          // Skip until comma or }
          skip_balanced_until(
              [&] { return at(TokKind::Comma) || at(TokKind::RBrace); },
              /*stop_on_unbalanced_close=*/true);
        }
      } else {
        diag_.error(peek().loc, "expected enum variant");
        advance();
      }
      if (!consume(TokKind::Comma))
        break;
    }
    expect(TokKind::RBrace);
    Decl *d = make_decl(DeclKind::EnumDef);
    d->name = name;
    d->n_enum_vars = u32(vars.size());
    d->enum_vars = arena_.copy_vec(vars);
    return d;
  }

  Decl *parse_struct() {
    expect(TokKind::Kw_struct);
    Symbol name = expect_decl_name("struct");
    if (!name.valid())
      return nullptr;
    // Optional type parameters
    skip_paren_group();
    // Optional constraint after parameters: struct T(...), 'n > 0 = {...}
    if (consume(TokKind::Comma)) {
      while (!at(TokKind::Eof) && !at(TokKind::Equal))
        advance();
    }
    expect(TokKind::Equal);
    expect(TokKind::LBrace);
    std::vector<StructField> fields;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      if (!at(TokKind::Ident)) {
        diag_.error(peek().loc, "expected field name");
        advance();
        continue;
      }
      StructField f;
      f.name = peek().value;
      advance();
      expect_ctx(TokKind::Colon, "after struct field name");
      f.ty = parse_type();
      fields.push_back(f);
      if (!consume(TokKind::Comma))
        break;
    }
    expect_ctx(TokKind::RBrace, "to close struct definition");
    Decl *d = make_decl(DeclKind::StructDef);
    d->name = name;
    d->n_fields = u32(fields.size());
    d->fields = arena_.copy_vec(fields);
    return d;
  }

  Decl *parse_union() {
    expect(TokKind::Kw_union);
    // `union clause name = Variant : ty` appends a single variant
    // to a pre-declared scattered union. Parse it as a normal
    // UnionDef with a single entry and is_clause=true — sema's
    // register_decl path merges it into the existing UnionInfo.
    bool is_clause = consume(TokKind::Kw_clause);
    Symbol name = expect_decl_name("union");
    if (!name.valid())
      return nullptr;
    if (is_clause) {
      expect(TokKind::Equal);
      UnionVariant v;
      if (at(TokKind::Ident)) {
        v.name = peek().value;
        advance();
      }
      if (consume(TokKind::Colon))
        v.ty = parse_type();
      Decl *d = make_decl(DeclKind::UnionDef);
      d->name = name;
      d->n_union_vars = 1;
      d->union_vars = arena_.make<UnionVariant>(v);
      d->is_clause = true;
      return d;
    }
    skip_paren_group();
    expect(TokKind::Equal);
    expect(TokKind::LBrace);
    std::vector<UnionVariant> vars;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      UnionVariant v;
      if (at(TokKind::Ident)) {
        v.name = peek().value;
        advance();
        if (consume(TokKind::Colon))
          v.ty = parse_type();
        vars.push_back(v);
      } else {
        diag_.error(peek().loc, "expected union variant");
        advance();
      }
      if (!consume(TokKind::Comma))
        break;
    }
    expect(TokKind::RBrace);
    Decl *d = make_decl(DeclKind::UnionDef);
    d->name = name;
    d->n_union_vars = u32(vars.size());
    d->union_vars = arena_.copy_vec(vars);
    return d;
  }

  Decl *parse_register() {
    expect(TokKind::Kw_register);
    Symbol name = expect_decl_name("register");
    if (!name.valid())
      return nullptr;
    expect(TokKind::Colon);
    TypeNode *ty = parse_type();
    // Optional initializer: register R : ty = e
    Expr *init = nullptr;
    if (consume(TokKind::Equal))
      init = parse_expr();
    Decl *d = make_decl(DeclKind::RegisterDef);
    d->name = name;
    d->type = ty;
    d->expr = init;
    return d;
  }

  Decl *parse_overload() {
    expect(TokKind::Kw_overload);
    if (at(TokKind::Kw_operator))
      advance();
    Symbol overload_name{0};
    if (at(TokKind::Ident)) {
      overload_name = peek().value;
      advance();
    } else if (!at(TokKind::Equal)) {
      // Operator overload: any non-`=` token is accepted. Use the
      // operator's source spelling (e.g. "&", "|", "<<") so the
      // overload set keys match how the parser names the operator
      // call expression at every use site.
      overload_name = interner_.intern(infix_name(peek().kind));
      advance();
    }
    expect(TokKind::Equal);
    expect(TokKind::LBrace);
    std::vector<Symbol> alts;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      if (at(TokKind::Ident)) {
        alts.push_back(peek().value);
        advance();
      } else {
        advance();
      }
      if (!consume(TokKind::Comma)) {
        if (!at(TokKind::RBrace))
          advance();
      }
    }
    expect(TokKind::RBrace);
    Decl *d = make_decl(DeclKind::Overload);
    d->name = overload_name;
    d->bf_n_fields = u32(alts.size());
    if (!alts.empty()) {
      d->bf_field_names = arena_.copy_vec(alts); // reuse field for alt list
    }
    return d;
  }

  // Skip every token up to (but not consuming) the next top-level decl
  // start. Used by every "Phase 2: ignore the body of this stanza"
  // path — constraints, fixity, options, scattered ends, mapping bail.
  void skip_to_next_decl() {
    while (!at(TokKind::Eof) && !at_top_level_decl_start())
      advance();
  }

  bool at_top_level_decl_start() {
    switch (peek().kind) {
    case TokKind::Kw_function:
    case TokKind::Kw_val:
    case TokKind::Kw_let:
    case TokKind::Kw_type:
    case TokKind::Kw_enum:
    case TokKind::Kw_struct:
    case TokKind::Kw_union:
    case TokKind::Kw_register:
    case TokKind::Kw_overload:
    case TokKind::Kw_scattered:
    case TokKind::Kw_clause:
    case TokKind::Kw_mapping:
    case TokKind::Kw_bitfield:
    case TokKind::Kw_infix:
    case TokKind::Kw_infixl:
    case TokKind::Kw_infixr:
    case TokKind::Kw_default:
    case TokKind::Kw_newtype:
    case TokKind::Kw_end:
    case TokKind::HashInclude:
    case TokKind::HashOption:
    case TokKind::HashIfdef:
    case TokKind::HashDefine:
    case TokKind::HashIfndef:
    case TokKind::HashEndif:
    case TokKind::HashElse:
    case TokKind::Hash:
      return true;
    default:
      return false;
    }
  }

  Decl *parse_scattered() {
    expect(TokKind::Kw_scattered);
    // `scattered function name : T -> U` acts as a forward declaration
    // for later `function clause name(pat) = body` definitions. We
    // treat it as a plain ValSpec so the signature lands in the global
    // symbol table and clause-merging in sema can pick the return type
    // from there.
    if (consume(TokKind::Kw_function)) {
      Symbol fname;
      if (at(TokKind::Ident)) {
        fname = peek().value;
        advance();
      }
      TypeNode *ty = nullptr;
      if (consume(TokKind::Colon))
        ty = parse_type();
      // Skip a trailing effect annotation or other noise up to the
      // next top-level decl keyword.
      skip_to_next_decl();
      Decl *d = make_decl(DeclKind::ValSpec);
      d->name = fname;
      d->type = ty;
      return d;
    }
    // `scattered union name` is a forward declaration. Emit an empty
    // UnionDef so sema registers a UnionInfo shell that later
    // `union clause name = Variant : ty` decls can append to.
    if (consume(TokKind::Kw_union)) {
      Symbol uname;
      if (at(TokKind::Ident)) {
        uname = peek().value;
        advance();
      }
      // Optional type parameter list: `scattered union X ('a : Type)`.
      skip_paren_group();
      Decl *d = make_decl(DeclKind::UnionDef);
      d->name = uname;
      d->n_union_vars = 0;
      d->union_vars = nullptr;
      return d;
    }
    // `scattered enum name` — same shape as scattered union, emit
    // an empty EnumDef shell that later `enum clause` decls extend.
    if (consume(TokKind::Kw_enum)) {
      Symbol ename;
      if (at(TokKind::Ident)) {
        ename = peek().value;
        advance();
      }
      Decl *d = make_decl(DeclKind::EnumDef);
      d->name = ename;
      d->n_enum_vars = 0;
      d->enum_vars = nullptr;
      return d;
    }
    // Other scattered kinds (mapping): parse the name and drop the body.
    if (at(TokKind::Kw_mapping)) {
      advance();
    }
    if (at(TokKind::Ident))
      advance();
    // Skip until next decl
    skip_to_next_decl();
    return make_decl(DeclKind::Scattered);
  }

  Decl *parse_clause() {
    expect(TokKind::Kw_clause);
    return parse_clause_body(/*is_mapping=*/false);
  }

  // Parse the body of a clause (after `clause` keyword has been consumed).
  // Used by both `clause name = ...` and `mapping clause name = ...`.
  Decl *parse_clause_body(bool is_mapping = false) {
    Symbol name;
    if (at(TokKind::Ident)) {
      name = peek().value;
      advance();
    }
    // Check if this is a mapping clause (has `<->` or `=>`) or
    // a function clause (has `(` or `=`).
    // Lookahead to distinguish. When is_mapping is true (from
    // `mapping clause ...`), we already know it's a mapping.
    {
      size_t save = pos_;
      int depth = 0;
      bool is_mapping_clause = is_mapping;
      while (!is_mapping_clause && !at(TokKind::Eof) && !at_top_level_decl_start()) {
        if (at(TokKind::LParen) || at(TokKind::LBrace) ||
            at(TokKind::LBracket))
          depth++;
        else if (at(TokKind::RParen) || at(TokKind::RBrace) ||
                 at(TokKind::RBracket))
          depth--;
        if (depth == 0 && (at(TokKind::BiArrow) || at(TokKind::FatArrow))) {
          is_mapping = true;
          break;
        }
        if (depth == 0 && at(TokKind::Equal)) {
          // Could be a function clause `clause f(pat) = body`.
          break;
        }
        advance();
      }
      pos_ = save;
      if (is_mapping_clause) {
        // Parse as a mapping clause: = pat <-> expr
        // Lookahead for the <-> to find where the LHS ends and RHS begins.
        consume(TokKind::Equal); // consume the `=` separator

        // Find the <-> position to split LHS and RHS.
        size_t lhs_start = pos_;
        size_t biarrow_pos = pos_;
        {
          int depth = 0;
          while (!at(TokKind::Eof) && !at_top_level_decl_start()) {
            if (at(TokKind::LParen) || at(TokKind::LBrace) ||
                at(TokKind::LBracket))
              depth++;
            else if (at(TokKind::RParen) || at(TokKind::RBrace) ||
                     at(TokKind::RBracket))
              depth--;
            if (depth == 0 && at(TokKind::BiArrow)) {
              biarrow_pos = pos_;
              break;
            }
            advance();
          }
        }
        if (biarrow_pos == lhs_start) {
          // Couldn't find <->, skip the clause.
          skip_balanced_until([&] { return at_top_level_decl_start(); },
                              /*stop_on_unbalanced_close=*/false);
          return make_decl(DeclKind::Clause);
        }
        // Parse LHS as pattern.
        pos_ = lhs_start;
        MatchArm a;
        a.pat = parse_pattern();
        if (consume(TokKind::Kw_if))
          a.guard = parse_expr_or();
        // Skip to and consume <->.
        pos_ = biarrow_pos;
        consume(TokKind::BiArrow);
        // Parse RHS as expression. For some clauses (with `: type`
        // annotations in concat patterns), parsing may fail. In that
        // case, skip the entire clause.
        {
          size_t pre_expr = pos_;
          a.body = parse_expr();
          // If the parser stopped before the next clause/decl start
          // and we're at an unexpected token, the parse failed.
          // Restore and skip.
          if (at(TokKind::At) || at(TokKind::Colon)) {
            pos_ = pre_expr;
            skip_balanced_until([&] { return at_top_level_decl_start(); },
                                /*stop_on_unbalanced_close=*/false);
            return make_decl(DeclKind::Clause);
          }
        }
        // Optional `when guard` clause.
        if (consume_contextual_kw("when"))
          a.guard = parse_expr_or();
        // Build a clause function for the forward direction.
        // The param_pat is the LHS pattern (used by the clause merger
        // for the outer match dispatch). The body is the RHS expression
        // (directly returned when the pattern matches).
        Symbol arg_name = interner_.intern("__map_arg");
        Param *p = arena_.make<Param>();
        p->name = arg_name;
        Param **ps = arena_.make<Param *>(p);
        FunDef *fd = arena_.make<FunDef>();
        fd->name = name;
        fd->n_params = 1;
        fd->params = ps;
        fd->body = a.body; // directly the RHS expression
        fd->param_pat = a.pat;
        fd->clause_guard = a.guard;
        fd->is_clause = true;
        Decl *d = make_decl(DeclKind::FunDef);
        d->name = name;
        d->fun = fd;
        // Try backwards direction too.
        Pattern *bp = expr_to_pattern(a.body);
        Expr *be = pattern_to_expr(a.pat);
        if (bp && be) {
          Symbol bname = interner_.intern(
              std::string(interner_.str(name)) + "_backwards");
          MatchArm ba;
          ba.pat = bp;
          ba.body = be;
          Expr *bscrut = make_expr(ExprKind::Var);
          bscrut->name = arg_name;
          Expr *bm = make_expr(ExprKind::Match);
          bm->body = bscrut;
          bm->n_arms = 1;
          bm->arms = arena_.make<MatchArm>(ba);
          FunDef *bfd = arena_.make<FunDef>();
          bfd->name = bname;
          bfd->n_params = 1;
          bfd->params = ps;
          bfd->body = bm;
          bfd->param_pat = bp;
          bfd->is_clause = true;
          Decl *bd = make_decl(DeclKind::FunDef);
          bd->name = bname;
          bd->fun = bfd;
          pending_decls_.push_back(bd);
        }
        return d;
      }
    }
    // Function clause or other: skip the body.
    skip_balanced_until([&] { return at_top_level_decl_start(); },
                        /*stop_on_unbalanced_close=*/false);
    return make_decl(DeclKind::Clause);
  }

  // Convert a literal pattern into the equivalent literal expression.
  // Used by parse_mapping when synthesising the backwards function:
  // a clause's left side is parsed as a pattern but, in the backwards
  // direction, becomes the value the arm body returns. Returns null
  // for any pattern shape that can't be turned into an expression
  // unambiguously (Var, Wildcard, Constructor, Concat, ...) — those
  // mappings only get the forward direction synthesised.
  Expr *pattern_to_expr(Pattern *p) {
    if (!p)
      return nullptr;
    Expr *e = arena_.make<Expr>();
    e->range = p->range;
    switch (p->kind) {
    case PatKind::IntLit:
      e->kind = ExprKind::IntLit;
      e->int_val = p->int_val;
      return e;
    case PatKind::BitsLit:
      e->kind = ExprKind::BitsLit;
      e->name = p->name;
      return e;
    case PatKind::StringLit:
      e->kind = ExprKind::StringLit;
      e->name = p->name;
      return e;
    case PatKind::BoolLit:
      e->kind = ExprKind::BoolLit;
      e->bool_val = p->bool_val;
      return e;
    case PatKind::Var:
      // A bare identifier pattern — typically an enum variant (the
      // common case in `mapping priv_bits : ... <-> Privilege`) but
      // also a regular bound variable. Emit it as ExprKind::Var;
      // sema disambiguates by consulting enum_variant_value.
      e->kind = ExprKind::Var;
      e->name = p->name;
      return e;
    case PatKind::Tuple: {
      e->kind = ExprKind::Tuple;
      std::vector<Expr *> kids;
      kids.reserve(p->n_children);
      for (u32 i = 0; i < p->n_children; i++) {
        Expr *k = pattern_to_expr(p->children[i]);
        if (!k)
          return nullptr;
        kids.push_back(k);
      }
      e->n_children = u32(kids.size());
      e->children = arena_.copy_vec(kids);
      return e;
    }
    case PatKind::Constructor: {
      // Zero-arg constructor (`None`, `User`, ...) reads as a Var in
      // expression position. Multi-arg reads as a Call.
      if (p->n_children == 0) {
        e->kind = ExprKind::Var;
        e->name = p->name;
        return e;
      }
      e->kind = ExprKind::Call;
      e->name = p->name;
      std::vector<Expr *> kids;
      kids.reserve(p->n_children);
      for (u32 i = 0; i < p->n_children; i++) {
        Expr *k = pattern_to_expr(p->children[i]);
        if (!k)
          return nullptr;
        kids.push_back(k);
      }
      e->n_children = u32(kids.size());
      e->children = arena_.copy_vec(kids);
      return e;
    }
    default:
      return nullptr;
    }
  }

  // Convert a literal expression into the equivalent pattern. Mirror of
  // pattern_to_expr — used to flip a clause's right side into the
  // backwards function's match arm pattern.
  Pattern *expr_to_pattern(Expr *e) {
    if (!e)
      return nullptr;
    Pattern *p = arena_.make<Pattern>();
    p->range = e->range;
    switch (e->kind) {
    case ExprKind::IntLit:
      p->kind = PatKind::IntLit;
      p->int_val = e->int_val;
      return p;
    case ExprKind::BitsLit:
      p->kind = PatKind::BitsLit;
      p->name = e->name;
      return p;
    case ExprKind::StringLit:
      p->kind = PatKind::StringLit;
      p->name = e->name;
      return p;
    case ExprKind::BoolLit:
      p->kind = PatKind::BoolLit;
      p->bool_val = e->bool_val;
      return p;
    case ExprKind::Var:
      // Mirror image of the Var/zero-arg-Constructor case in
      // pattern_to_expr. Sema resolves whether this is a binding
      // pattern or an enum-variant match.
      p->kind = PatKind::Var;
      p->name = e->name;
      return p;
    case ExprKind::Tuple: {
      p->kind = PatKind::Tuple;
      std::vector<Pattern *> kids;
      kids.reserve(e->n_children);
      for (u32 i = 0; i < e->n_children; i++) {
        Pattern *k = expr_to_pattern(e->children[i]);
        if (!k)
          return nullptr;
        kids.push_back(k);
      }
      p->n_children = u32(kids.size());
      p->children = arena_.copy_vec(kids);
      return p;
    }
    case ExprKind::Call: {
      // Constructor-like call (`Some(x)`, `Ctor(a, b)`). Zero-arg
      // constructors come in as ExprKind::Var (above).
      p->kind = PatKind::Constructor;
      p->name = e->name;
      std::vector<Pattern *> kids;
      kids.reserve(e->n_children);
      for (u32 i = 0; i < e->n_children; i++) {
        Pattern *k = expr_to_pattern(e->children[i]);
        if (!k)
          return nullptr;
        kids.push_back(k);
      }
      p->n_children = u32(kids.size());
      p->children = arena_.copy_vec(kids);
      return p;
    }
    default:
      return nullptr;
    }
  }

  Decl *parse_mapping() {
    SourceLoc start = peek().loc;
    expect(TokKind::Kw_mapping);
    // `mapping clause name = pat <-> expr` — scattered mapping clause.
    if (consume(TokKind::Kw_clause)) {
      return parse_clause_body(/*is_mapping=*/true);
    }
    Symbol name;
    if (at(TokKind::Ident)) {
      name = peek().value;
      advance();
    }
    // `mapping name : LhsTy <-> RhsTy = { lhs1 <-> rhs1, ... }`
    // Phase 2 supports the forward direction only: each clause's
    // left side is parsed as a pattern, the right side as an
    // expression. We synthesize a regular function whose body is a
    // match over the parameter, so sema and IR don't need to know
    // mappings exist at all.
    TypeNode *lhs_ty = nullptr;
    TypeNode *rhs_ty = nullptr;
    if (consume(TokKind::Colon)) {
      lhs_ty = parse_type();
      if (consume(TokKind::BiArrow))
        rhs_ty = parse_type();
    }
    // Skip an optional `effect { ... }` annotation, etc., until `=`.
    if (!at(TokKind::Equal)) {
      // Tolerate `mapping foo = { ... }` without an explicit type
      // signature by leaving lhs/rhs as null — sema will fall back
      // to Unknown and the function still lowers.
    }
    if (!consume(TokKind::Equal)) {
      // Couldn't find `=`. Bail out as a no-op decl.
      skip_to_next_decl();
      return make_decl(DeclKind::Mapping);
    }
    expect(TokKind::LBrace);
    std::vector<MatchArm> arms;
    std::vector<MatchArm> back_arms;
    bool back_ok = true;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      // `forwards` / `backwards` keywords restrict a clause to one
      // direction only. We parse and categorize accordingly.
      bool forwards_only = consume_contextual_kw("forwards");
      bool backwards_only = !forwards_only && consume_contextual_kw("backwards");
      MatchArm a;
      a.pat = parse_pattern();
      if (consume(TokKind::Kw_if))
        a.guard = parse_expr_or();
      if (!consume(TokKind::BiArrow)) {
        // Bidirectional clauses also accept `=>` in some dialects.
        consume(TokKind::FatArrow);
      }
      a.body = parse_expr();
      // Optional `when guard` clause.
      if (consume_contextual_kw("when")) {
        a.guard = parse_expr_or();
      }
      if (!backwards_only)
        arms.push_back(a);
      // Try to flip the clause for the backwards function: the rhs
      // becomes the arm pattern and the lhs becomes the arm body.
      // Skipped if either side isn't a literal-shaped pattern/expr
      // (Var bindings, constructors, concat, ...). When any clause
      // can't flip, the backwards function isn't synthesised.
      if (back_ok && !forwards_only) {
        if (backwards_only) {
          // `backwards pat => expr` is already in backwards-direction
          // shape: pat matches the backwards arg, expr is the result.
          // Take it as-is instead of flipping.
          MatchArm b;
          b.pat = a.pat;
          b.guard = a.guard;
          b.body = a.body;
          back_arms.push_back(b);
        } else {
          // Bidirectional clause `pat <-> expr`: flip pat ↔ expr so
          // the rhs becomes the backwards arm's pattern and the lhs
          // becomes its result. Requires both sides be convertible
          // (literals / Vars / tuples / constructors).
          Pattern *bp = expr_to_pattern(a.body);
          Expr *be = pattern_to_expr(a.pat);
          if (bp && be) {
            MatchArm b;
            b.pat = bp;
            b.guard = a.guard;
            b.body = be;
            back_arms.push_back(b);
          } else {
            back_ok = false;
            back_arms.clear();
          }
        }
      }
      if (!consume(TokKind::Comma))
        break;
    }
    expect(TokKind::RBrace);
    // Synthesize a single-parameter match function: the forward
    // direction takes lhs_ty → rhs_ty and dispatches on `arms`. The
    // backwards direction (synthesised below when every clause flipped
    // successfully) is the same shape with arg/return types swapped
    // and `back_arms` instead.
    Symbol arg_name = interner_.intern("__map_arg");
    auto build_match_fn = [&](Symbol fn_name, TypeNode *arg_ty,
                              TypeNode *ret_ty,
                              const std::vector<MatchArm> &arm_list) -> Decl * {
      Param *p = arena_.make<Param>();
      p->name = arg_name;
      p->ty = arg_ty;
      Param **ps = arena_.make<Param *>(p);
      Expr *scrut = make_expr(ExprKind::Var);
      scrut->name = arg_name;
      Expr *m = make_expr(ExprKind::Match);
      m->body = scrut;
      m->n_arms = u32(arm_list.size());
      m->arms = arena_.copy_vec(arm_list);
      FunDef *fd = arena_.make<FunDef>();
      fd->name = fn_name;
      fd->n_params = 1;
      fd->params = ps;
      fd->return_ty = ret_ty;
      fd->body = m;
      Decl *d = make_decl(DeclKind::FunDef);
      d->name = fn_name;
      d->fun = fd;
      return d;
    };
    Decl *d = build_match_fn(name, lhs_ty, rhs_ty, arms);
    // Mark the forward decl as coming from a bidirectional mapping so
    // sema can recognise calls in either direction even when it can't
    // synthesise a backwards FunDef body from the clauses.
    if (d && lhs_ty && rhs_ty)
      d->is_mapping_forwards = true;
    // Synthesize the backwards function `<name>_backwards : RhsTy -> LhsTy`
    // when every clause flipped successfully and we have both type
    // annotations to populate the signature. Sail's convention is the
    // `_backwards` suffix; assemblers and pretty-printers call into it
    // directly when they need the reverse direction.
    if (back_ok && !back_arms.empty() && lhs_ty && rhs_ty) {
      Symbol bname =
          interner_.intern(std::string(interner_.str(name)) + "_backwards");
      Decl *bd = build_match_fn(bname, rhs_ty, lhs_ty, back_arms);
      bd->loc = start;
      pending_decls_.push_back(bd);
    }
    return d;
  }

  Decl *parse_bitfield() {
    expect(TokKind::Kw_bitfield);
    Symbol bf_name{0};
    if (at(TokKind::Ident)) {
      bf_name = peek().value;
      advance();
    }
    // Optional `: bits(N)` underlying type.
    u32 width = 0;
    TypeNode *underlying_tn = nullptr;
    if (consume(TokKind::Colon)) {
      TypeNode *t = parse_type();
      underlying_tn = t;
      if (t && t->kind == TypeNodeKind::Bits) {
        width = u32(t->bits_width);
      }
    }
    expect(TokKind::Equal);
    expect(TokKind::LBrace);
    // Each bit-range endpoint is either an IntLit or an Ident that
    // references a `type X : Int = N` alias. The Ident form can't be
    // folded here (the alias map hasn't been built yet), so record
    // the Symbol and let sema resolve it.
    auto parse_endpoint = [&](i32 *out_lit, Symbol *out_ref) -> bool {
      if (at(TokKind::IntLit)) {
        *out_lit = i32(consume_int_lit_value(0));
        out_ref->id = 0;
        return true;
      }
      if (at(TokKind::Ident)) {
        *out_ref = peek().value;
        *out_lit = 0;
        advance();
        // Accept `ident +/- int_lit` so bitfields like `xlen - 1`
        // parse without losing the offset. sail-riscv writes
        //   MXL : xlen - 1 .. xlen - 2
        // on an xlenbits-typed bitfield. sema folds the ident via
        // let_const_value and adds the stored offset.
        if ((at(TokKind::Minus) || at(TokKind::Plus)) &&
            peek(1).kind == TokKind::IntLit) {
          bool neg = at(TokKind::Minus);
          advance();
          i32 off = i32(consume_int_lit_value(0));
          *out_lit = neg ? -off : off;
        }
        return true;
      }
      return false;
    };
    // Each field: ident : hi .. lo  (or ident : i for single bit).
    std::vector<Symbol> names;
    std::vector<i32> his, los;
    std::vector<Symbol> his_ref, los_ref;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      if (at(TokKind::Ident)) {
        Symbol fn = peek().value;
        advance();
        if (consume(TokKind::Colon)) {
          i32 hi = 0, lo = 0;
          Symbol hi_ref{0}, lo_ref{0};
          if (parse_endpoint(&hi, &hi_ref)) {
            // Two-token .. lookahead.
            if (at(TokKind::Dot) && peek(1).kind == TokKind::Dot) {
              advance();
              advance();
              if (parse_endpoint(&lo, &lo_ref)) {
                names.push_back(fn);
                his.push_back(hi);
                los.push_back(lo);
                his_ref.push_back(hi_ref);
                los_ref.push_back(lo_ref);
              }
            } else {
              lo = hi;
              lo_ref = hi_ref;
              names.push_back(fn);
              his.push_back(hi);
              los.push_back(lo);
              his_ref.push_back(hi_ref);
              los_ref.push_back(lo_ref);
            }
          }
        }
      } else {
        advance();
      }
      if (!consume(TokKind::Comma)) {
        if (!at(TokKind::RBrace))
          advance();
      }
    }
    expect(TokKind::RBrace);
    Decl *d = make_decl(DeclKind::Bitfield);
    d->name = bf_name;
    d->bf_width = width ? width : 64;
    // Hang on to the underlying `bits(...)` TypeNode so sema can
    // re-fold the width through type aliases once the alias map is
    // populated — the parser can't do that itself.
    d->type = underlying_tn;
    d->bf_n_fields = u32(names.size());
    if (!names.empty()) {
      d->bf_field_names = arena_.copy_vec(names);
      d->bf_field_hi = arena_.copy_vec(his);
      d->bf_field_lo = arena_.copy_vec(los);
      d->bf_field_hi_ref = arena_.copy_vec(his_ref);
      d->bf_field_lo_ref = arena_.copy_vec(los_ref);
    }
    return d;
  }

  Decl *parse_fixity() {
    advance(); // infix/infixl/infixr
    if (at(TokKind::IntLit))
      advance();
    // The operator can be an identifier (e.g., `mod`) OR a punctuation
    // operator (which the lexer has already classified). Accept any
    // single non-decl-keyword token.
    if (!at(TokKind::Eof) && !at_top_level_decl_start())
      advance();
    return make_decl(DeclKind::Fixity);
  }

  Decl *parse_constraint_decl() {
    expect(TokKind::Kw_constraint);
    // constraint <constraint> ;  — skip until next top-level
    skip_to_next_decl();
    return make_decl(DeclKind::Constraint);
  }

  Decl *parse_include() {
    expect(TokKind::HashInclude);
    if (at(TokKind::StringLit)) {
      advance();
    } else if (at(TokKind::Lt)) {
      // Skip angle-bracket include: <name.sail>
      advance();
      while (!at(TokKind::Eof) && !at(TokKind::Gt))
        advance();
      if (at(TokKind::Gt))
        advance();
    }
    return make_decl(DeclKind::Include);
  }

  Decl *parse_option() {
    expect(TokKind::HashOption);
    // Skip until newline-equivalent: Sail's $option is line-based; we
    // approximate by skipping until the next top-level start.
    skip_to_next_decl();
    return make_decl(DeclKind::Pragma);
  }

  Decl *parse_default() {
    expect(TokKind::Kw_default);
    Decl *d = make_decl(DeclKind::Default);
    if (consume(TokKind::Kw_Order)) {
      // Phase 2 doesn't model the bit-order direction; we still need
      // to consume the keyword so the rest of the file parses cleanly.
      if (!consume(TokKind::Kw_dec) && !consume(TokKind::Kw_inc))
        diag_.error(peek().loc, "expected 'dec' or 'inc'");
      // Set _DEFAULT_ORDER_SET for $ifndef guards in standard library.
      pp_defines_.insert(interner_.intern("_DEFAULT_ORDER_SET").id);
    } else {
      // Skip unrecognised default for now.
      while (!at(TokKind::Eof) && !at(TokKind::Kw_function) &&
             !at(TokKind::Kw_val) && !at(TokKind::Kw_let) &&
             !at(TokKind::Kw_default))
        advance();
    }
    return d;
  }

  Decl *parse_function() {
    expect(TokKind::Kw_function);
    // `function clause name(pattern) = body` adds a pattern-matched
    // clause to the function `name`. Multiple clauses for the same
    // name get merged by sema into a single function whose body is a
    // match over the parameter tuple.
    bool is_clause = consume(TokKind::Kw_clause);
    Symbol name;
    if (consume(TokKind::Kw_operator)) {
      // The operator name follows. Accept punctuation or identifier.
      if (at(TokKind::Ident)) {
        name = peek().value;
        advance();
      } else {
        // Use the canonical infix name if known, else token kind name.
        const char *op = infix_name(peek().kind);
        if (op[0] != '?')
          name = interner_.intern(op);
        else
          name = interner_.intern(tok_kind_str(peek().kind));
        advance();
      }
    } else if (at(TokKind::Ident)) {
      name = peek().value;
      advance();
    } else {
      diag_.error(peek().loc, "expected function name");
      return nullptr;
    }

    // Optional inline type scheme: `function f forall 'n, 'n >= 0. ...`.
    // Real Sail specs sometimes attach the quantifier list directly to
    // the function definition rather than rely on a separate val spec.
    // Parse and discard — sema picks up parameter / return types from
    // the explicit annotations on each Param.
    if (at(TokKind::Kw_forall))
      parse_type_scheme();

    // Optional parameter list. The form `function f x = ...` (single
    // identifier without parens) is also legal.
    std::vector<Param *> params;
    std::vector<Pattern *> clause_arg_pats;
    Pattern *param_pat = nullptr;
    Expr *clause_guard = nullptr;
    if (consume(TokKind::LParen)) {
      // Real Sail accepts the implicit-clause form
      //   function f(0)         = body
      //   function f(_, 0)      = body
      //   function f(Some(x))   = body
      //   function f(n)         = body
      // — multiple definitions of the same function whose
      // parameters use literal / wildcard / constructor / tuple
      // patterns get merged into a single match-dispatched body,
      // exactly like `function clause f(pat) = body`. Always
      // parse parameters as patterns so we capture every shape;
      // promote to a clause iff any parameter pattern isn't a
      // simple Var (or the explicit `clause` keyword was given).
      // A pure Var-parameter list keeps the historical non-clause
      // path so single-definition functions don't pay for an
      // unnecessary match-arm wrap.
      while (!at(TokKind::RParen) && !at(TokKind::Eof)) {
        Param *p = arena_.make<Param>();
        p->loc = peek().loc;
        Pattern *pat = nullptr;
        if (at(TokKind::Underscore)) {
          pat = make_pattern(PatKind::Wildcard);
          advance();
        } else {
          pat = parse_pattern();
        }
        clause_arg_pats.push_back(pat);
        if (pat && pat->kind == PatKind::Var)
          p->name = pat->name;
        // Optional type annotation: x : ty
        if (consume(TokKind::Colon)) {
          p->ty = parse_type();
        }
        params.push_back(p);
        if (!consume(TokKind::Comma))
          break;
      }
      // Handle inline guard: `function clause f(pat if guard) = ...`
      // The `if guard` appears after all parameters, before `)`.
      if (consume(TokKind::Kw_if)) {
        clause_guard = parse_expr_or();
        is_clause = true;
      }
      expect(TokKind::RParen);
      if (!is_clause) {
        for (Pattern *pat : clause_arg_pats) {
          if (!pat || pat->kind != PatKind::Var) {
            is_clause = true;
            break;
          }
        }
      }
      // Pure-Var (or empty) parameter lists: drop the patterns
      // so the historical non-clause path (which uses Param::name)
      // handles them as before.
      if (!is_clause)
        clause_arg_pats.clear();
    } else if (at(TokKind::Ident) || at(TokKind::Underscore)) {
      // For clauses like `function clause execute JALR(imm, rs1, rd)`,
      // parse the whole thing as a pattern (JALR(imm, rs1, rd) is a
      // constructor pattern used as the clause's match arm).
      if (is_clause) {
        Pattern *pat = parse_pattern();
        clause_arg_pats.push_back(pat);
        Param *p = arena_.make<Param>();
        p->loc = peek().loc;
        if (pat && pat->kind == PatKind::Var)
          p->name = pat->name;
        params.push_back(p);
      } else {
        // function f x = ...
        Param *p = arena_.make<Param>();
        p->loc = peek().loc;
        if (at(TokKind::Ident))
          p->name = peek().value;
        advance();
        params.push_back(p);
      }
    }

    // Optional return type: `-> T` or `: FullType` (val-spec style).
    // When the colon form is used (`: ParamTy -> RetTy`), we skip the
    // parameter types and extract just the return type.
    TypeNode *ret_ty = nullptr;
    if (consume(TokKind::Arrow)) {
      ret_ty = parse_type();
    } else if (at(TokKind::Colon)) {
      // `: FullType` inline val-spec style.
      // Skip the full type annotation — the parameter types are already
      // known from the param list, and the return type can be inferred
      // by sema from the val-spec.
      advance(); // skip :
      skip_balanced_until(
          [&] { return at(TokKind::Equal) || at(TokKind::Kw_if) ||
                       at_top_level_decl_start(); },
          /*stop_on_unbalanced_close=*/false);
    }

    // Optional clause guard: `function f(pat) if guard = body`.
    // The guard becomes the match arm's guard in sema's merge pass.
    // The presence of an `if` here promotes the function to a
    // clause regardless of its parameter shapes — real Sail accepts
    //   function f(n) if n < 0 = -1
    //   function f(n)          = 1
    // without the explicit `clause` keyword.
    // Parse with the non-assignment entry point so the trailing
    // `= body` isn't mistaken for an assignment.
    if (consume(TokKind::Kw_if)) {
      clause_guard = parse_expr_or();
      if (!is_clause) {
        // Implicit-clause promotion. If the parameter list was
        // pure-Var we cleared clause_arg_pats above; rebuild it
        // from the Param names so the sema merge pass sees one
        // pattern per parameter.
        is_clause = true;
        if (clause_arg_pats.empty()) {
          for (Param *p : params) {
            Pattern *pat = nullptr;
            if (p->name.valid()) {
              pat = make_pattern(PatKind::Var);
              pat->name = p->name;
            } else {
              pat = make_pattern(PatKind::Wildcard);
            }
            clause_arg_pats.push_back(pat);
          }
        }
      }
    }

    expect_ctx(TokKind::Equal, "in function definition");
    Expr *body = parse_expr();

    // For clauses, assemble the per-argument patterns into a single
    // Pattern that the sema merge pass will use as the match arm.
    if (is_clause && !clause_arg_pats.empty()) {
      if (clause_arg_pats.size() == 1) {
        param_pat = clause_arg_pats[0];
      } else {
        Pattern *tp = make_pattern(PatKind::Tuple);
        tp->n_children = u32(clause_arg_pats.size());
        tp->children = arena_.copy_vec(clause_arg_pats);
        param_pat = tp;
      }
    }

    FunDef *fd = arena_.make<FunDef>();
    fd->name = name;
    fd->n_params = u32(params.size());
    fd->params = arena_.copy_vec(params);
    fd->return_ty = ret_ty;
    fd->body = body;
    fd->param_pat = param_pat;
    fd->clause_guard = clause_guard;
    fd->is_clause = is_clause;

    Decl *d = make_decl(DeclKind::FunDef);
    d->name = name;
    d->fun = fd;
    // Mutually-recursive function group: `function f(x) = ... and
    // g(y) = ... and h(z) = ...`. Each `and` introduces another
    // FunDef that shares the outer `function` keyword. We push the
    // continuations into pending_decls_ so the parse() loop drains
    // them as separate top-level decls.
    while (consume(TokKind::Kw_and)) {
      Decl *cont = parse_function_continuation();
      if (cont)
        pending_decls_.push_back(cont);
    }
    return d;
  }

  // Parse a continuation `<name>(params) [-> ty] = body` after an
  // `and` keyword in a `function f and g and h` group. Same shape as
  // parse_function but skips the leading `function` keyword and
  // doesn't recurse into another `and` chain itself (the outer loop
  // in parse_function handles that).
  Decl *parse_function_continuation() {
    SourceLoc start = peek().loc;
    Symbol name;
    if (at(TokKind::Ident)) {
      name = peek().value;
      advance();
    } else {
      diag_.error(peek().loc, "expected function name after 'and'");
      return nullptr;
    }
    std::vector<Param *> params;
    if (consume(TokKind::LParen)) {
      while (!at(TokKind::RParen) && !at(TokKind::Eof)) {
        Param *p = arena_.make<Param>();
        p->loc = peek().loc;
        if (at(TokKind::Ident)) {
          p->name = peek().value;
          advance();
        } else if (at(TokKind::Underscore)) {
          advance();
        }
        if (consume(TokKind::Colon))
          p->ty = parse_type();
        params.push_back(p);
        if (!consume(TokKind::Comma))
          break;
      }
      expect(TokKind::RParen);
    }
    TypeNode *ret_ty = nullptr;
    if (consume(TokKind::Arrow))
      ret_ty = parse_type();
    expect(TokKind::Equal);
    Expr *body = parse_expr();
    FunDef *fd = arena_.make<FunDef>();
    fd->name = name;
    fd->n_params = u32(params.size());
    fd->params = arena_.copy_vec(params);
    fd->return_ty = ret_ty;
    fd->body = body;
    Decl *d = make_decl(DeclKind::FunDef);
    d->name = name;
    d->fun = fd;
    d->loc = start;
    return d;
  }

  // Skip a brace-delimited block (extern annotation, etc.).
  void skip_braced() {
    if (consume(TokKind::LBrace))
      drain_to_close(TokKind::RBrace);
  }

  Decl *parse_val() {
    expect(TokKind::Kw_val);
    // Forms accepted:
    //   val name : type-scheme
    //   val name = pure {ext} : type-scheme
    //   val name = "extern" : type-scheme
    //   val operator op : type-scheme
    Symbol name;
    if (at(TokKind::Kw_operator)) {
      advance();
      if (at(TokKind::Ident) || at(TokKind::InfixOp)) {
        name = peek().value;
        advance();
      } else {
        name = interner_.intern(tok_kind_str(peek().kind));
        advance();
      }
    } else if (at(TokKind::Ident)) {
      name = peek().value;
      advance();
    } else if (at(TokKind::StringLit)) {
      // val "extern_name" : ty — extern declaration form.
      name = peek().value;
      advance();
    } else {
      diag_.error(peek().loc, "expected val name");
      return nullptr;
    }

    // Optional `= extern-annotation`.
    if (consume(TokKind::Equal)) {
      // Optional purity / implicit / "impure" keyword spelled as ident.
      consume(TokKind::Kw_pure);
      consume(TokKind::Kw_implicit);
      if (at(TokKind::Ident)) {
        std::string_view n = interner_.str(peek().value);
        if (n == "impure" || n == "monadic" || n == "barrier")
          advance();
      }
      if (at(TokKind::LBrace)) {
        skip_braced();
      } else if (at(TokKind::StringLit)) {
        advance(); // "extern_name"
      }
    }

    expect_ctx(TokKind::Colon, "in val declaration");
    if (at(TokKind::Kw_forall))
      parse_type_scheme();
    TypeNode *ty = parse_type();
    // Mapping val spec: `val name : LhsTy <-> RhsTy`. Emit the forward
    // ValSpec (LhsTy -> RhsTy) here; the sema mapping-redirect relies
    // on `name_backwards` having a real Fn type in globals when the
    // mapping body is too complex for parse_mapping to synthesise a
    // backward FunDef. Queue a matching ValSpec for `name_backwards`
    // via pending_decls_ so the call-site type-check picks the right
    // direction even when only the forward body exists.
    TypeNode *rhs_ty = nullptr;
    if (consume(TokKind::BiArrow)) {
      rhs_ty = parse_type();
      ty = make_fn_type_node(ty, rhs_ty);
    }
    Decl *d = make_decl(DeclKind::ValSpec);
    d->name = name;
    d->type = ty;
    if (rhs_ty)
      d->is_mapping_forwards = true;
    if (rhs_ty && ty && ty->kind == TypeNodeKind::Fn && ty->n_children == 1 &&
        ty->children[0] && name.valid()) {
      Symbol back_name = interner_.intern(
          std::string(interner_.str(name)) + "_backwards");
      TypeNode *back_fn = make_fn_type_node(rhs_ty, ty->children[0]);
      Decl *bd = make_decl(DeclKind::ValSpec);
      bd->name = back_name;
      bd->type = back_fn;
      pending_decls_.push_back(bd);
    }
    // Stamp forall Set constraints onto the Decl.
    if (!forall_sets_.empty()) {
      u32 n = u32(forall_sets_.size());
      d->n_tv_sets = n;
      std::vector<Symbol> names;
      std::vector<u32> offsets;
      std::vector<u32> counts;
      std::vector<i64> all_vals;
      for (auto &[tv_id, vals] : forall_sets_) {
        names.push_back(Symbol{tv_id});
        offsets.push_back(u32(all_vals.size()));
        counts.push_back(u32(vals.size()));
        all_vals.insert(all_vals.end(), vals.begin(), vals.end());
      }
      d->tv_set_names = arena_.copy_vec(names);
      d->tv_set_offsets = arena_.copy_vec(offsets);
      d->tv_set_counts = arena_.copy_vec(counts);
      d->tv_set_vals = arena_.copy_vec(all_vals);
      forall_sets_.clear();
    }
    return d;
  }

  // Parse a `forall ... .` type-scheme header. Extracts `'tv in {v, ...}`
  // Set constraints and stores them in forall_sets_ so sema can pass them
  // to the SIR builder for per-value specialization. Everything else in
  // the forall clause is drained.
  void parse_type_scheme() {
    expect(TokKind::Kw_forall);
    forall_sets_.clear();
    // Scan tokens between `forall` and `.`, looking for `'name in {vals}`.
    while (!at(TokKind::Dot) && !at(TokKind::Eof)) {
      if (at(TokKind::TypeVar)) {
        Symbol tv = peek().value;
        advance();
        if (consume(TokKind::Kw_in) && at(TokKind::LBrace)) {
          advance(); // consume '{'
          std::vector<i64> vals;
          while (at(TokKind::IntLit)) {
            vals.push_back(consume_int_lit_value());
            if (!consume(TokKind::Comma))
              break;
          }
          if (consume(TokKind::RBrace) && !vals.empty()) {
            forall_sets_[tv.id] = std::move(vals);
          }
        }
      } else {
        advance(); // skip other tokens (commas, constraints, etc.)
      }
    }
    expect(TokKind::Dot);
  }

  Decl *parse_let_decl() {
    expect(TokKind::Kw_let);
    // Top-level let with optional pattern or single name and optional type.
    // Forms:
    //   let x = e
    //   let x : T = e
    //   let (x, y) = e
    //   let (x : T, y) = e
    Symbol name;
    TypeNode *ty = nullptr;
    if (consume(TokKind::LParen)) {
      // Pattern form — for Phase 2 we skip until ')'.
      drain_to_close(TokKind::RParen);
    } else {
      if (!at(TokKind::Ident)) {
        diag_.error(peek().loc, "expected name in let");
        return nullptr;
      }
      name = peek().value;
      advance();
      if (consume(TokKind::Colon))
        ty = parse_type();
    }
    expect_ctx(TokKind::Equal, "in let binding");
    Expr *e = parse_expr();
    Decl *d = make_decl(DeclKind::Let);
    d->name = name;
    d->type = ty;
    d->expr = e;
    return d;
  }

  // ---- Numeric type expressions (NExp) ----
  // Used inside type-level positions like bits('n + 'm), int(8), etc.
  NExp *parse_nexp() { return parse_nexp_add(); }

  NExp *parse_nexp_add() {
    NExp *l = parse_nexp_mul();
    while (at(TokKind::Plus) || at(TokKind::Minus)) {
      bool plus = at(TokKind::Plus);
      advance();
      NExp *r = parse_nexp_mul();
      NExp *e = arena_.make<NExp>();
      e->kind = plus ? NExpKind::Add : NExpKind::Sub;
      e->l = l;
      e->r = r;
      l = e;
    }
    return l;
  }

  NExp *parse_nexp_mul() {
    NExp *l = parse_nexp_atom();
    while (at(TokKind::Star) || at(TokKind::Caret)) {
      bool is_exp = at(TokKind::Caret);
      advance();
      NExp *r = parse_nexp_atom();
      NExp *e = arena_.make<NExp>();
      if (is_exp) {
        // 2 ^ n → store as App("__nexp_exp", l, r)
        e->kind = NExpKind::App;
        e->name = interner_.intern("__nexp_exp");
        e->l = l;
        e->r = r;
      } else {
        e->kind = NExpKind::Mul;
        e->l = l;
        e->r = r;
      }
      l = e;
    }
    return l;
  }

  NExp *parse_nexp_atom() {
    NExp *e = arena_.make<NExp>();
    if (at(TokKind::IntLit)) {
      e->kind = NExpKind::Const;
      e->int_val = consume_int_lit_value();
      return e;
    }
    if (at(TokKind::Minus)) {
      advance();
      NExp *inner = parse_nexp_atom();
      e->kind = NExpKind::Neg;
      e->l = inner;
      return e;
    }
    if (at(TokKind::TypeVar)) {
      e->kind = NExpKind::Var;
      e->name = peek().value;
      advance();
      return e;
    }
    if (at(TokKind::Ident)) {
      // Named function in nexp position: div('n,'m), mod, ...
      Symbol name = peek().value;
      advance();
      if (consume(TokKind::LParen)) {
        // Skip args; we record only the function name for Phase 2.
        drain_to_close(TokKind::RParen);
      }
      e->kind = NExpKind::App;
      e->name = name;
      return e;
    }
    if (consume(TokKind::LParen)) {
      NExp *inner = parse_nexp();
      expect(TokKind::RParen);
      return inner;
    }
    // `if cond then nexp else nexp` — type-level conditional.
    // We can't resolve the condition at parse time, so store it as an
    // App node and let sema deal with it.
    if (at(TokKind::Kw_if)) {
      advance();
      // Skip the condition (an expression, not an nexp).
      skip_balanced_until(
          [&] { return at(TokKind::Kw_then); },
          /*stop_on_unbalanced_close=*/true);
      expect(TokKind::Kw_then);
      NExp *then_branch = parse_nexp();
      expect(TokKind::Kw_else);
      NExp *else_branch = parse_nexp();
      // Store as an App with a synthetic name and both branches.
      e->kind = NExpKind::App;
      e->name = interner_.intern("__nexp_if");
      e->l = then_branch;
      e->r = else_branch;
      return e;
    }
    diag_.error(peek().loc, "expected numeric type expression, got {}",
                tok_kind_str(peek().kind));
    e->kind = NExpKind::Const;
    return e;
  }

  // ---- Type expressions ----
  TypeNode *parse_type() { return parse_type_arrow(); }

  TypeNode *parse_type_arrow() {
    TypeNode *t = parse_type_app();
    if (consume(TokKind::Arrow)) {
      TypeNode *result = parse_type_arrow();
      // Optional effect set: `-> ty effect { rmem, wmem, ... }`. We
      // don't track effects yet, so consume and discard. Some specs
      // also write `pure` instead of an effect block.
      if (consume_contextual_kw("effect")) {
        if (at(TokKind::LBrace))
          skip_braced();
      } else {
        consume(TokKind::Kw_pure);
      }
      return make_fn_type_node(t, result);
    }
    return t;
  }

  TypeNode *parse_type_app() {
    SourceLoc start = peek().loc;
    TypeNode *t = arena_.make<TypeNode>();
    t->range.begin = start;
    switch (peek().kind) {
    case TokKind::Kw_implicit: {
      advance();
      // implicit('n)
      if (consume(TokKind::LParen)) {
        t->width_nexp = parse_nexp();
        expect(TokKind::RParen);
      }
      t->kind = TypeNodeKind::Implicit;
      break;
    }
    case TokKind::TypeVar: {
      t->kind = TypeNodeKind::Var;
      t->name = peek().value;
      advance();
      break;
    }
    case TokKind::Ident: {
      // Named type, possibly applied: list(T), vector(N, T), range(a,b),
      // user-defined. Also: built-in type names that look like idents
      // (`bits`, `int`, `bool`, `unit`, `string`, `bit`, `nat`, `real`).
      Symbol name = peek().value;
      std::string_view n = interner_.str(name);
      advance();
      if (n == "unit") {
        t->kind = TypeNodeKind::Unit;
        break;
      }
      if (n == "bool") {
        t->kind = TypeNodeKind::Bool;
        // Optional constraint argument: bool('p)
        if (consume(TokKind::LParen)) {
          drain_to_close(TokKind::RParen);
        }
        break;
      }
      if (n == "string") {
        t->kind = TypeNodeKind::String;
        break;
      }
      if (n == "int") {
        if (consume(TokKind::LParen)) {
          t->kind = TypeNodeKind::IntLit;
          t->width_nexp = parse_nexp();
          expect(TokKind::RParen);
        } else {
          t->kind = TypeNodeKind::Int;
        }
        break;
      }
      if (n == "bits") {
        t->kind = TypeNodeKind::Bits;
        if (consume(TokKind::LParen)) {
          NExp *w = parse_nexp();
          t->width_nexp = w;
          if (w && w->kind == NExpKind::Const)
            t->bits_width = w->int_val;
          expect(TokKind::RParen);
        }
        break;
      }
      if (n == "range") {
        // Phase 2 doesn't model range bounds; we still need to drain
        // the two nexp arguments so the closing ')' lines up.
        expect(TokKind::LParen);
        t->kind = TypeNodeKind::Range;
        parse_nexp();
        expect(TokKind::Comma);
        parse_nexp();
        expect(TokKind::RParen);
        break;
      }
      if (n == "atom") {
        expect(TokKind::LParen);
        t->kind = TypeNodeKind::Atom;
        t->width_nexp = parse_nexp();
        expect(TokKind::RParen);
        break;
      }
      if (n == "vector") {
        expect(TokKind::LParen);
        t->kind = TypeNodeKind::Vector;
        t->width_nexp = parse_nexp();
        if (consume(TokKind::Comma)) {
          // Sail's vector(N, dec, T) — drop the order if present.
          if (at(TokKind::Kw_dec) || at(TokKind::Kw_inc)) {
            advance();
            if (consume(TokKind::Comma))
              t->elem = parse_type();
          } else {
            t->elem = parse_type();
          }
        }
        expect(TokKind::RParen);
        break;
      }
      if (n == "bitvector") {
        expect(TokKind::LParen);
        t->kind = TypeNodeKind::Bits;
        t->width_nexp = parse_nexp();
        if (consume(TokKind::Comma)) {
          if (at(TokKind::Kw_dec) || at(TokKind::Kw_inc))
            advance();
        }
        expect(TokKind::RParen);
        break;
      }
      if (n == "list") {
        expect(TokKind::LParen);
        t->kind = TypeNodeKind::List;
        t->elem = parse_type();
        expect(TokKind::RParen);
        break;
      }
      if (n == "bit") {
        // 'bit' is normally a keyword-like type alias for bits(1). It
        // appears as a regular Ident here.
        t->kind = TypeNodeKind::Bit;
        break;
      }
      if (n == "real") {
        t->kind = TypeNodeKind::Real;
        break;
      }
      if (n == "nat") {
        // nat = range(0, ∞) — represent as Int for Phase 2.
        t->kind = TypeNodeKind::Int;
        break;
      }
      // Generic type application or named type.
      if (consume(TokKind::LParen)) {
        auto args =
            parse_comma_list(TokKind::RParen, &Parser::parse_type_or_nexp_arg);
        t->kind = TypeNodeKind::App;
        t->name = name;
        t->n_children = u32(args.size());
        t->children = arena_.copy_vec(args);
      } else {
        t->kind = TypeNodeKind::Named;
        t->name = name;
      }
      break;
    }
    case TokKind::LBrace: {
      // Set type {8, 16, 32, 64} or existential {'n, C. T}
      advance();
      // Heuristic: if first token is IntLit, it's a set type like
      // `{16, 32, 64}` (sail-x86 uses these for opsize / vector-length
      // refinements). Capture the values into the TypeNode so the
      // SIR builder's case-split-on-bounded-set rewrite can read them.
      if (at(TokKind::IntLit)) {
        std::vector<i64> vals;
        while (at(TokKind::IntLit)) {
          vals.push_back(consume_int_lit_value());
          if (!consume(TokKind::Comma))
            break;
        }
        expect(TokKind::RBrace);
        t->kind = TypeNodeKind::Set;
        if (!vals.empty()) {
          t->n_set = u32(vals.size());
          t->set_vals = arena_.copy_vec(vals);
        }
      } else {
        // Existential `{ 'tv [, constraint ...]. T }` — Sail's witness-of
        // existential type form used for e.g. `type nfields = { 'q,
        // nfields_range('q). int('q) }`. We don't model the quantifier
        // / constraint part, but the body type after the `.` is what
        // matters for value-shape checks downstream. Scan for the `.`
        // at nesting depth 1 (ours), drain tokens before it, then parse
        // the body type.
        int depth = 0;
        size_t save = pos_;
        bool found_dot = false;
        while (!at(TokKind::Eof)) {
          if (at(TokKind::LParen) || at(TokKind::LBrace) ||
              at(TokKind::LBracket)) {
            depth++;
          } else if (at(TokKind::RParen) || at(TokKind::RBrace) ||
                     at(TokKind::RBracket)) {
            if (depth == 0)
              break;
            depth--;
          } else if (depth == 0 && at(TokKind::Dot)) {
            advance();
            found_dot = true;
            break;
          }
          advance();
        }
        if (found_dot) {
          TypeNode *body = parse_type();
          expect(TokKind::RBrace);
          if (body)
            *t = *body;
          else
            t->kind = TypeNodeKind::Unit;
        } else {
          // No `.` — not an existential we recognize. Restore and skip.
          pos_ = save;
          drain_to_close(TokKind::RBrace);
          t->kind = TypeNodeKind::Unit;
        }
      }
      break;
    }
    case TokKind::LParen: {
      advance();
      auto elems = parse_comma_list(TokKind::RParen, &Parser::parse_type);
      if (elems.empty()) {
        t->kind = TypeNodeKind::Unit;
      } else if (elems.size() == 1) {
        *t = *elems[0];
      } else {
        t->kind = TypeNodeKind::Tuple;
        t->n_children = u32(elems.size());
        t->children = arena_.copy_vec(elems);
      }
      break;
    }
    default:
      diag_.error(peek().loc, "expected type, got {}",
                  tok_kind_str(peek().kind));
      advance();
      t->kind = TypeNodeKind::Unit;
      break;
    }
    t->range.end = peek().loc;
    return t;
  }

  // For type application arguments: a numeric expression or a type.
  // We try numeric first if the next token is an IntLit, TypeVar, or
  // arithmetic-leading.
  TypeNode *parse_type_or_nexp_arg() {
    if (at(TokKind::IntLit) || at(TokKind::TypeVar) || at(TokKind::Minus)) {
      // Wrap as IntLit type holder for now.
      TypeNode *t = arena_.make<TypeNode>();
      t->kind = TypeNodeKind::IntLit;
      t->width_nexp = parse_nexp();
      return t;
    }
    return parse_type();
  }

  // ---- Expressions ----
  // Top-level expression accepts type ascription `e : ty` at the lowest
  // precedence (after assignment), so things like `(zero_extend(x) : dword)`
  // and `f(e : ty)` parse correctly.
  Expr *parse_expr() {
    Expr *e = parse_expr_assign();
    if (at(TokKind::Colon)) {
      advance();
      TypeNode *ty = parse_type();
      Expr *cast = make_expr(ExprKind::Cast);
      cast->value = e;
      cast->ty = ty;
      cast->range = e->range;
      return cast;
    }
    return e;
  }

  // Inside [...] we don't want to consume `..` as field access.
  Expr *parse_expr_inside_bracket() { return parse_expr_binop(1); }

  Expr *parse_expr_assign() {
    Expr *lhs = parse_expr_or();
    if (at(TokKind::Equal) && lhs &&
        (lhs->kind == ExprKind::Var || lhs->kind == ExprKind::Field ||
         lhs->kind == ExprKind::Index || lhs->kind == ExprKind::Tuple ||
         lhs->kind == ExprKind::Call /* setter form */)) {
      advance();
      Expr *rhs = parse_expr_assign();
      Expr *e = make_expr(ExprKind::Assign);
      e->value = rhs;
      e->body = lhs;
      e->name = lhs->name;
      e->range.begin = lhs->range.begin;
      e->range.end = peek().loc;
      return e;
    }
    return lhs;
  }

  // Tiny precedence-climbing for binary infix ops. Roughly C-like:
  //   ||  <  &&  <  |  <  ^  <  &  <  ==/!=  <  <,<=,>,>=  <  <<,>>  <  +,-
  //   <  *,/,%
  // Bitwise ops are below comparisons so `x > 0 & y > 0` parses as
  // `(x > 0) & (y > 0)` rather than `((x > 0) & y) > 0`.
  // Single source of truth for infix-operator precedence and the
  // operator-spelling that the binop call site interns. Both
  // infix_prec and infix_name look up this table.
  //
  // `::` desugars to Cons at parse time so the existing list builtin
  // routing in sir_build picks it up unchanged.
  struct InfixOp {
    TokKind kind;
    int prec;
    const char *name;
  };
  static constexpr InfixOp kInfixOps[] = {
      {TokKind::Implies, 0, "==>"},
      {TokKind::PipePipe, 1, "||"},    {TokKind::AmpAmp, 2, "&&"},
      {TokKind::Pipe, 3, "|"},         {TokKind::Caret, 4, "^"},
      {TokKind::Amp, 5, "&"},          {TokKind::EqualEqual, 6, "=="},
      {TokKind::BangEqual, 6, "!="},   {TokKind::ColonColon, 6, "Cons"},
      {TokKind::Lt, 7, "<"},           {TokKind::Le, 7, "<="},
      {TokKind::Gt, 7, ">"},           {TokKind::Ge, 7, ">="},
      {TokKind::LtSigned, 7, "<_s"},   {TokKind::LeSigned, 7, "<=_s"},
      {TokKind::GtSigned, 7, ">_s"},   {TokKind::GeSigned, 7, ">=_s"},
      {TokKind::LtUnsigned, 7, "<_u"}, {TokKind::LeUnsigned, 7, "<=_u"},
      {TokKind::GtUnsigned, 7, ">_u"}, {TokKind::GeUnsigned, 7, ">=_u"},
      {TokKind::At, 8, "@"},           {TokKind::ShiftL, 9, "<<"},
      {TokKind::ShiftR, 9, ">>"},      {TokKind::AShiftR, 9, ">>>"},
      {TokKind::RotateL, 9, "<<<"},
      {TokKind::Plus, 10, "+"},        {TokKind::Minus, 10, "-"},
      {TokKind::Star, 11, "*"},        {TokKind::Slash, 11, "/"},
      {TokKind::Percent, 11, "%"},
  };

  static const InfixOp *lookup_infix(TokKind k) {
    for (const InfixOp &op : kInfixOps)
      if (op.kind == k)
        return &op;
    return nullptr;
  }

  int infix_prec(TokKind k) {
    const InfixOp *op = lookup_infix(k);
    return op ? op->prec : -1;
  }

  const char *infix_name(TokKind k) {
    const InfixOp *op = lookup_infix(k);
    return op ? op->name : "?";
  }

  Expr *parse_expr_or() { return parse_expr_binop(0); }

  Expr *parse_expr_binop(int min_prec) {
    Expr *lhs = parse_expr_unary();
    while (true) {
      int prec = infix_prec(peek().kind);
      if (prec < min_prec)
        break;
      TokKind op = peek().kind;
      advance();
      // `::` is right-associative so `1 :: 2 :: nil` parses as
      // Cons(1, Cons(2, nil)). Every other op is left-associative
      // and recurses with prec + 1.
      int next_min = (op == TokKind::ColonColon) ? prec : prec + 1;
      Expr *rhs = parse_expr_binop(next_min);
      lhs = make_call(interner_.intern(infix_name(op)), {lhs, rhs},
                      {lhs->range.begin, peek().loc});
    }
    return lhs;
  }

  Expr *parse_expr_unary() {
    if (at(TokKind::Minus) || at(TokKind::Bang) || at(TokKind::Tilde)) {
      TokKind op = peek().kind;
      SourceLoc start = peek().loc;
      advance();
      Expr *operand = parse_expr_unary();
      Symbol name = interner_.intern(
          op == TokKind::Minus ? "neg" : (op == TokKind::Bang ? "not" : "~"));
      return make_call(name, {operand}, {start, peek().loc});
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
        auto args = parse_comma_list(TokKind::RParen, &Parser::parse_expr);
        e = make_call(e ? e->name : Symbol{}, args, {start, peek().loc});
      } else if (at(TokKind::Dot) && peek(1).kind == TokKind::Ident) {
        advance(); // .
        Expr *f = make_expr(ExprKind::Field);
        f->value = e;
        f->name = peek().value;
        advance();
        f->range.begin = e->range.begin;
        f->range.end = peek().loc;
        e = f;
      } else if (consume(TokKind::LBracket)) {
        // e[i] or e[hi..lo]
        Expr *lo = parse_expr_inside_bracket();
        Expr *hi = nullptr;
        if (at(TokKind::Dot) && peek(1).kind == TokKind::Dot) {
          advance();
          advance();
          hi = parse_expr_inside_bracket();
        }
        expect(TokKind::RBracket);
        Expr *idx = make_expr(ExprKind::Index);
        idx->value = e;
        idx->idx_lo = lo;
        idx->idx_hi = hi;
        idx->range.begin = e->range.begin;
        idx->range.end = peek().loc;
        e = idx;
      } else {
        break;
      }
    }
    return e;
  }

  // Parse `config path.key.subkey` as a string-argument call to
  // sail_config_get_int / sail_config_get_bool / etc.  For now we
  // just build a Call to `__config("<path>")` and let sema resolve
  // the right runtime function.
  Expr *parse_config_expr() {
    SourceLoc start = peek().loc;
    expect(TokKind::Kw_config);
    // Collect dotted path: `base.xlen`, `extensions.M.supported`, etc.
    std::string path;
    while (at(TokKind::Ident)) {
      if (!path.empty())
        path += '.';
      path += interner_.str(peek().value);
      advance();
      if (!consume(TokKind::Dot))
        break;
    }
    // Handle `config path : type` annotation — the colon is sometimes
    // followed by a type annotation in expression context (e.g.
    // `trunc(config memory.dtb_address : bits(64))`).
    // We skip the type annotation for now.
    if (consume(TokKind::Colon)) {
      (void)parse_type();
    }
    // Build a call: __config("path.key")
    Symbol config_fn = interner_.intern("__config");
    Expr *arg = make_expr(ExprKind::StringLit);
    arg->name = interner_.intern(path);
    arg->range = range_from(start);
    Expr *e = make_call(config_fn, {arg}, range_from(start));
    return e;
  }

  Expr *parse_expr_primary() {
    SourceLoc start = peek().loc;
    if (at(TokKind::IntLit)) {
      Expr *e = make_expr(ExprKind::IntLit);
      e->int_val = consume_int_lit_value();
      e->range = range_from(start);
      return e;
    }
    if (at(TokKind::StringLit)) {
      Expr *e = make_expr(ExprKind::StringLit);
      e->name = peek().value;
      advance();
      e->range = range_from(start);
      return e;
    }
    if (at(TokKind::BitsLit)) {
      Expr *e = make_expr(ExprKind::BitsLit);
      e->name = peek().value;
      advance();
      e->range = range_from(start);
      return e;
    }
    if (at(TokKind::Kw_true) || at(TokKind::Kw_false)) {
      Expr *e = make_expr(ExprKind::BoolLit);
      e->bool_val = at(TokKind::Kw_true);
      advance();
      e->range = range_from(start);
      return e;
    }
    // Sail's `internal_plet pat = e in body` form, used by lowered
    // output and some hand-written specs. Check before the generic
    // Ident path so it isn't swallowed as a Var lookup.
    if (consume_contextual_kw("internal_plet")) {
      return parse_let_in_body(start);
    }
    // __FILE__ and __LINE__ macros — expand to string/int literals.
    if (at(TokKind::Ident)) {
      std::string_view n = interner_.str(peek().value);
      if (n == "__FILE__") {
        advance();
        Expr *e = make_expr(ExprKind::StringLit);
        // Use the source file name from the source location.
        e->name = interner_.intern("<unknown>");
        e->range = range_from(start);
        return e;
      }
      if (n == "__LINE__") {
        advance();
        Expr *e = make_expr(ExprKind::IntLit);
        e->int_val = 0;
        e->range = range_from(start);
        return e;
      }
    }
    // `config path.key.subkey` — runtime configuration lookup.
    if (at(TokKind::Kw_config)) {
      return parse_config_expr();
    }
    // `constraint(expr)` — test a type-level constraint at runtime.
    // Desugar to a call to __constraint(expr).
    if (at(TokKind::Kw_constraint)) {
      advance();
      expect(TokKind::LParen);
      // The argument is a type-level constraint expression. For now,
      // parse it as a regular expression.
      Expr *arg = parse_expr();
      expect(TokKind::RParen);
      Symbol fn = interner_.intern("constraint");
      return make_call(fn, {arg}, range_from(start));
    }
    // Plain identifier or numeric type variable: both lower to a Var
    // lookup. ('n in expression position refers to the numeric value
    // of the type variable; sema resolves it from the surrounding
    // context.)
    if (at(TokKind::Ident) || at(TokKind::TypeVar)) {
      Expr *e = make_expr(ExprKind::Var);
      e->name = peek().value;
      advance();
      e->range = range_from(start);
      return e;
    }
    if (at(TokKind::LParen)) {
      advance();
      if (consume(TokKind::RParen)) {
        Expr *e = make_expr(ExprKind::UnitLit);
        e->range = range_from(start);
        return e;
      }
      Expr *first = parse_expr();
      // Type ascription: (e : ty)
      if (consume(TokKind::Colon)) {
        TypeNode *ty = parse_type();
        expect(TokKind::RParen);
        Expr *e = make_expr(ExprKind::Cast);
        e->value = first;
        e->ty = ty;
        e->range = range_from(start);
        return e;
      }
      if (consume(TokKind::Comma)) {
        // Tuple
        std::vector<Expr *> elems = {first};
        elems.push_back(parse_expr());
        while (consume(TokKind::Comma))
          elems.push_back(parse_expr());
        expect(TokKind::RParen);
        Expr *e = make_expr(ExprKind::Tuple);
        e->n_children = u32(elems.size());
        e->children = arena_.copy_vec(elems);
        e->range = range_from(start);
        return e;
      }
      expect(TokKind::RParen);
      return first;
    }
    if (at(TokKind::LBracket)) {
      // List literal [| e, e, ... |] or empty [||]. The lexer doesn't
      // tokenise [| / |] as single tokens, so we recognise them via
      // adjacency. Two complications:
      //   1. [||] lexes as [, ||, ] because the lexer greedily folds
      //      || into PipePipe.
      //   2. `e |]` lexes as e, |, ] but the binop parser eats the |
      //      as a bitwise-or operator. We work around this by parsing
      //      each element with min_prec 4, which excludes ||, |, &&
      //      and assignment. Users who want |/||/&& inside an element
      //      must parenthesise.
      // The result desugars to a chain of Cons calls so the existing
      // list-builtin routing in sir_build handles it unchanged.
      bool is_empty_list = peek(1).kind == TokKind::PipePipe &&
                           peek(2).kind == TokKind::RBracket;
      bool is_open = is_empty_list || peek(1).kind == TokKind::Pipe;
      if (is_open) {
        advance(); // [
        std::vector<Expr *> elems;
        if (is_empty_list) {
          advance(); // ||
          advance(); // ]
        } else {
          advance(); // |
          if (!(at(TokKind::Pipe) && peek(1).kind == TokKind::RBracket)) {
            elems.push_back(parse_expr_binop(4));
            while (consume(TokKind::Comma)) {
              // Tolerate a trailing comma right before |].
              if (at(TokKind::Pipe) && peek(1).kind == TokKind::RBracket)
                break;
              elems.push_back(parse_expr_binop(4));
            }
          }
          if (at(TokKind::Pipe) && peek(1).kind == TokKind::RBracket) {
            advance(); // |
            advance(); // ]
          } else {
            diag_.error(peek().loc, "expected |] to close list literal");
          }
        }
        // Build Cons(e0, Cons(e1, ..., Cons(eN, Nil()))) from the right.
        Symbol nil_sym = interner_.intern("Nil");
        Symbol cons_sym = interner_.intern("Cons");
        Expr *acc = make_call(nil_sym, {}, range_from(start));
        for (size_t i = elems.size(); i > 0; i--)
          acc = make_call(cons_sym, {elems[i - 1], acc}, range_from(start));
        return acc;
      }
      // Vector literal [e, e, ...] or vector update [e with i = v].
      // For [e with i = v], we need lookahead to detect the `with` keyword.
      // Scan for `with` at depth 1 before any `,` or `]`.
      {
        advance(); // consume [
        bool is_vec_update = false;
        {
          size_t probe = pos_;
          int depth = 1;
          while (pos_ < toks_.size() && depth > 0) {
            if (at(TokKind::LBracket) || at(TokKind::LParen) ||
                at(TokKind::LBrace))
              depth++;
            else if (at(TokKind::RBracket) || at(TokKind::RParen) ||
                     at(TokKind::RBrace)) {
              depth--;
              if (depth == 0)
                break;
            }
            if (depth == 1 && at(TokKind::Comma))
              break;
            if (depth == 1 && at_contextual_kw("with")) {
              is_vec_update = true;
              break;
            }
            advance();
          }
          pos_ = probe;
        }
        if (is_vec_update) {
          // [vec_expr with index = value, ...]
          Expr *vec_expr = parse_expr();
          consume_contextual_kw("with");
          // Parse one or more `index = value` pairs.
          Expr *result = vec_expr;
          do {
            Expr *idx_hi = parse_expr_binop(4);
            Expr *idx_lo = nullptr;
            // Check for range: `hi .. lo = val`
            if (at(TokKind::Dot) && peek(1).kind == TokKind::Dot) {
              advance(); advance(); // skip ..
              idx_lo = parse_expr_binop(4);
            }
            expect(TokKind::Equal);
            Expr *val = parse_expr_binop(4);
            if (idx_lo) {
              // Subrange update: vector_update_subrange(v, hi, lo, val)
              Symbol update_sym = interner_.intern("vector_update_subrange");
              result = make_call(update_sym, {result, idx_hi, idx_lo, val}, range_from(start));
            } else {
              // Single index: vector_update(v, idx, val)
              Symbol update_sym = interner_.intern("vector_update");
              result = make_call(update_sym, {result, idx_hi, val}, range_from(start));
            }
          } while (consume(TokKind::Comma) && !at(TokKind::RBracket));
          expect(TokKind::RBracket);
          return result;
        }
        auto elems = parse_comma_list(TokKind::RBracket, &Parser::parse_expr);
        Expr *e = make_expr(ExprKind::Vector);
        e->n_children = u32(elems.size());
        e->children = arena_.copy_vec(elems);
        e->range = range_from(start);
        return e;
      }
    }
    if (at(TokKind::LBrace)) {
      // Could be a block or a struct-update expression `{ e with f = v }`.
      // Lookahead: scan past the opening { for the keyword `with` at depth 1
      // before any `;` or matching `}`.
      size_t save = pos_;
      advance(); // consume {
      bool is_update = false;
      int depth = 1;
      while (!at(TokKind::Eof) && depth > 0) {
        if (at(TokKind::LBrace) || at(TokKind::LParen) || at(TokKind::LBracket))
          depth++;
        else if (at(TokKind::RBrace) || at(TokKind::RParen) ||
                 at(TokKind::RBracket)) {
          depth--;
          if (depth == 0)
            break;
        }
        if (depth == 1 && at(TokKind::Semicolon))
          break;
        if (depth == 1 && at_contextual_kw("with")) {
          is_update = true;
          break;
        }
        advance();
      }
      pos_ = save;
      if (is_update) {
        advance(); // {
        Expr *base = parse_expr();
        // Expect 'with' identifier
        consume_contextual_kw("with");
        auto fields = parse_struct_field_inits();
        Expr *e = make_expr(ExprKind::StructUpdate);
        e->value = base;
        e->n_fields = u32(fields.size());
        e->fields = arena_.copy_vec(fields);
        e->range = range_from(start);
        return e;
      }
      return parse_block();
    }
    if (consume(TokKind::Kw_struct)) {
      // struct { f = e, ... }
      expect(TokKind::LBrace);
      auto fields = parse_struct_field_inits();
      Expr *e = make_expr(ExprKind::StructLit);
      e->n_fields = u32(fields.size());
      e->fields = arena_.copy_vec(fields);
      e->range = range_from(start);
      return e;
    }
    // `pure { e }` asserts that an effectful expression can be treated
    // as pure. We don't track effects yet, so the wrapper is just an
    // identity over the inner block expression.
    if (consume(TokKind::Kw_pure)) {
      if (at(TokKind::LBrace))
        return parse_block();
      // Less common form: `pure expr` without braces.
      return parse_expr();
    }
    if (consume(TokKind::Kw_match)) {
      Expr *scrut = parse_expr();
      auto arms = parse_match_arms();
      Expr *e = make_expr(ExprKind::Match);
      e->body = scrut;
      e->n_arms = u32(arms.size());
      e->arms = arena_.copy_vec(arms);
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_throw)) {
      Expr *e = make_expr(ExprKind::Throw);
      if (!at(TokKind::Semicolon) && !at(TokKind::RBrace))
        e->value = parse_expr();
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_try)) {
      Expr *body = parse_expr();
      expect(TokKind::Kw_catch);
      auto arms = parse_match_arms();
      Expr *e = make_expr(ExprKind::Try);
      e->body = body;
      e->n_arms = u32(arms.size());
      e->arms = arena_.copy_vec(arms);
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_assert)) {
      // assert(e1[, e2])
      expect(TokKind::LParen);
      auto args = parse_comma_list(TokKind::RParen, &Parser::parse_expr);
      return make_call(interner_.intern("sail_assert"), args,
                       range_from(start));
    }
    if (consume(TokKind::Kw_foreach)) {
      // foreach (i from lo to hi [by step]) body
      // also: foreach (i from lo downto hi)
      Expr *e = make_expr(ExprKind::Foreach);
      if (consume(TokKind::LParen)) {
        if (at(TokKind::Ident)) {
          e->iter_name = peek().value;
          advance();
        }
        if (consume(TokKind::Kw_from))
          e->iter_lo = parse_expr();
        if (consume(TokKind::Kw_to)) {
          e->iter_hi = parse_expr();
        } else if (consume_contextual_kw("downto")) {
          e->iter_hi = parse_expr();
          e->iter_downto = true;
        }
        if (consume(TokKind::Kw_by))
          e->iter_step = parse_expr();
        expect(TokKind::RParen);
      }
      e->body = parse_expr();
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_while)) {
      Expr *cond = parse_expr();
      expect(TokKind::Kw_do);
      Expr *body = parse_expr();
      Expr *e = make_expr(ExprKind::While);
      e->cond = cond;
      e->body = body;
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_repeat)) {
      Expr *body = parse_expr();
      expect(TokKind::Kw_until);
      Expr *cond = parse_expr();
      Expr *e = make_expr(ExprKind::Repeat);
      e->body = body;
      e->cond = cond;
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_if)) {
      Expr *cond = parse_expr();
      expect(TokKind::Kw_then);
      Expr *then_e = parse_expr();
      Expr *else_e = nullptr;
      if (consume(TokKind::Kw_else)) {
        else_e = parse_expr();
      }
      Expr *e = make_expr(ExprKind::If);
      e->cond = cond;
      e->then_e = then_e;
      e->else_e = else_e;
      e->range = range_from(start);
      return e;
    }
    if (consume(TokKind::Kw_let)) {
      // let pat = e in e2
      return parse_let_in_body(start);
    }
    if (consume(TokKind::Kw_return)) {
      Expr *e = make_expr(ExprKind::Return);
      if (!at(TokKind::Semicolon) && !at(TokKind::RBrace))
        e->value = parse_expr();
      e->range = range_from(start);
      return e;
    }
    diag_.error(peek().loc, "expected expression, got {}",
                tok_kind_str(peek().kind));
    advance();
    Expr *e = make_expr(ExprKind::UnitLit);
    e->range = range_from(start);
    return e;
  }

  // Parse one statement inside a block. Statements include:
  //   let pat [: ty] = expr     (no `in`; binds in the rest of the block)
  //   var pat [: ty] = expr     (mutable binding)
  //   expr                      (expression statement)
  // The Sail Sail-style `let ... in body` form is parsed by parse_expr_primary.
  Expr *parse_stmt() {
    SourceLoc start = peek().loc;
    if (at(TokKind::Kw_let) || at(TokKind::Kw_var)) {
      // We need to disambiguate `let ... in body` (an expression) from
      // `let ... ;` (a statement). Look ahead: scan past the binding for
      // the next `in` vs `;`/`}` at the same depth. Easier: try the
      // statement form, then if we see `in` we'll have already parsed the
      // value and can wrap as a Let with body parsed afterwards.
      bool is_var = at(TokKind::Kw_var);
      advance();
      Pattern *pat = parse_pattern();
      TypeNode *ty = nullptr;
      if (consume(TokKind::Colon))
        ty = parse_type();
      expect(TokKind::Equal);
      Expr *value = parse_expr();
      // If we see `in`, this is the expression form: build a Let expr.
      if (consume(TokKind::Kw_in)) {
        Expr *body = parse_expr();
        Expr *let = make_expr(ExprKind::Let);
        let->pat = pat;
        let->value = value;
        let->body = body;
        let->ty = ty;
        let->range = range_from(start);
        return let;
      }
      // Statement form: produce a Let with empty body; the block builds
      // a chain of nested Lets so that scope works correctly.
      Expr *let = make_expr(ExprKind::Let);
      let->pat = pat;
      let->value = value;
      let->ty = ty;
      let->bool_val = is_var; // hijack to mark mutable
      let->range = range_from(start);
      return let;
    }
    return parse_expr();
  }

  Expr *parse_block() {
    SourceLoc start = peek().loc;
    expect(TokKind::LBrace);
    std::vector<Expr *> stmts;
    while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
      Expr *e = parse_stmt();
      if (e)
        stmts.push_back(e);
      if (consume(TokKind::Semicolon))
        continue;
      // No semicolon — either the last statement in the block, or a
      // parse error. In the error case, skip tokens to the next
      // statement boundary so we can report multiple block-level errors.
      if (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
        while (!at(TokKind::Semicolon) && !at(TokKind::RBrace) &&
               !at(TokKind::Eof))
          advance();
        if (consume(TokKind::Semicolon))
          continue;
      }
      break;
    }
    expect_ctx(TokKind::RBrace, "to close block");
    Expr *block = make_expr(ExprKind::Block);
    block->n_children = u32(stmts.size());
    block->children = arena_.copy_vec(stmts);
    block->range = range_from(start);
    return block;
  }

  // Wrap `inner` in a PatKind::Typed pattern carrying `ty`. Shared by
  // both concat-sub-pattern paths so the typed-wrap boilerplate lives
  // in one place.
  Pattern *wrap_typed(Pattern *inner, TypeNode *ty, SourceLoc start) {
    Pattern *t = make_pattern(PatKind::Typed);
    t->inner = inner;
    t->ty = ty;
    t->range = SourceRange{start, peek().loc};
    return t;
  }

  // Wrap `inner` in a PatKind::Typed pattern if the next tokens are
  // `: <type>` AND a `@` follows after the type. Used by concat
  // pattern parsing so `x : bits(5) @ y : bits(3)` sees each child
  // as a typed sub-pattern without interfering with callers
  // (parse_stmt, parse_function non-clause params) that handle
  // `: ty` themselves.
  Pattern *maybe_typed_for_concat(Pattern *inner, SourceLoc start) {
    if (!at(TokKind::Colon))
      return inner;
    size_t saved = pos_;
    advance(); // colon
    TypeNode *ty = parse_type();
    if (!at(TokKind::At)) {
      pos_ = saved; // backtrack — this `:` belongs to a caller.
      return inner;
    }
    return wrap_typed(inner, ty, start);
  }

  // Parse a concat sub-pattern: atom followed by an optional `: ty`.
  // Used after the first `@` has been seen, so the type annotation
  // unconditionally belongs to this sub-pattern.
  Pattern *parse_concat_child() {
    SourceLoc start = peek().loc;
    Pattern *p = parse_pattern_atom();
    if (p && consume(TokKind::Colon))
      return wrap_typed(p, parse_type(), start);
    return p;
  }

  Pattern *parse_pattern() {
    SourceLoc start = peek().loc;
    Pattern *p = parse_pattern_atom();
    // Bitvector concat: p1 @ p2 @ ... @ pN. The first child may
    // carry a `: ty` annotation too, but only recognise it as
    // pattern-local when a `@` follows — otherwise the `:` belongs
    // to the caller's parameter/let binding type suffix.
    if (p)
      p = maybe_typed_for_concat(p, start);
    if (p && at(TokKind::At)) {
      std::vector<Pattern *> kids;
      kids.push_back(p);
      while (consume(TokKind::At)) {
        Pattern *c = parse_concat_child();
        if (c)
          kids.push_back(c);
      }
      Pattern *cat = make_pattern(PatKind::BitsConcat);
      cat->n_children = u32(kids.size());
      cat->children = arena_.copy_vec(kids);
      cat->range = SourceRange{start, peek().loc};
      p = cat;
    }
    // String concat in patterns: `sep() ^ "mf8"` — used in mapping clauses.
    // Desugar to a call to `string_append` pattern.
    if (p && at(TokKind::Caret)) {
      std::vector<Pattern *> kids;
      kids.push_back(p);
      while (consume(TokKind::Caret)) {
        Pattern *c = parse_pattern_atom();
        if (c)
          kids.push_back(c);
      }
      // Fold right: a ^ b ^ c => string_append(a, string_append(b, c))
      p = kids.back();
      Symbol sa = interner_.intern("string_append");
      for (int i = (int)kids.size() - 2; i >= 0; i--) {
        p = make_ctor_pattern(sa, {kids[i], p}, {start, peek().loc});
      }
    }
    // List cons pattern: `h :: t`. Desugars to a Constructor pattern
    // named "Cons" with two children, matching the call-position
    // shape produced by the `::` operator. Right-associative so
    // `a :: b :: rest` parses as `Cons(a, Cons(b, rest))`. The IR
    // builder's Cons-pattern handling over SKind::List then walks
    // the chain via head/tail extracts.
    if (p && consume(TokKind::ColonColon)) {
      Pattern *rest = parse_pattern(); // recursive => right-assoc
      p = make_ctor_pattern(interner_.intern("Cons"), {p, rest},
                            {start, peek().loc});
    }
    // pat as name
    if (p && consume(TokKind::Kw_as)) {
      if (at(TokKind::Ident)) {
        Pattern *outer = make_pattern(PatKind::As);
        outer->name = peek().value;
        outer->inner = p;
        outer->range = SourceRange{start, peek().loc};
        advance();
        return outer;
      }
    }
    return p;
  }

  Pattern *parse_pattern_atom() {
    SourceLoc start = peek().loc;
    Pattern *p = arena_.make<Pattern>();
    p->range.begin = start;
    if (consume(TokKind::Underscore)) {
      p->kind = PatKind::Wildcard;
    } else if (at(TokKind::TypeVar)) {
      // let 'n = expr — bind a numeric type variable to a runtime
      // value. Keep the apostrophe-spelled name on the pattern; the
      // SIR Let lowering also creates a parallel locals_ entry
      // under the bare name so subsequent uses of either `'n` or
      // `n` resolve to the same value.
      p->kind = PatKind::Var;
      p->name = peek().value;
      advance();
    } else if (at(TokKind::Ident)) {
      Symbol n = peek().value;
      advance();
      // Could be a constructor: Foo(args) or just a var.
      if (consume(TokKind::LParen)) {
        auto args = parse_comma_list(TokKind::RParen, &Parser::parse_pattern);
        p->kind = PatKind::Constructor;
        p->name = n;
        p->n_children = u32(args.size());
        p->children = arena_.copy_vec(args);
      } else {
        p->kind = PatKind::Var;
        p->name = n;
      }
    } else if (at(TokKind::IntLit)) {
      p->kind = PatKind::IntLit;
      p->int_val = consume_int_lit_value();
    } else if (at(TokKind::Minus) && peek(1).kind == TokKind::IntLit) {
      // Negative integer literal: -<int>
      advance(); // consume '-'
      p->kind = PatKind::IntLit;
      p->int_val = -consume_int_lit_value();
    } else if (at(TokKind::BitsLit)) {
      p->kind = PatKind::BitsLit;
      p->name = peek().value;
      advance();
    } else if (at(TokKind::StringLit)) {
      p->kind = PatKind::StringLit;
      p->name = peek().value;
      advance();
    } else if (consume(TokKind::Kw_true)) {
      p->kind = PatKind::BoolLit;
      p->bool_val = true;
    } else if (consume(TokKind::Kw_false)) {
      p->kind = PatKind::BoolLit;
      p->bool_val = false;
    } else if (consume(TokKind::LParen)) {
      // Tuple pattern
      auto elems = parse_comma_list(TokKind::RParen, &Parser::parse_pattern);
      if (elems.size() == 1) {
        return elems[0];
      }
      p->kind = PatKind::Tuple;
      p->n_children = u32(elems.size());
      p->children = arena_.copy_vec(elems);
    } else if (at(TokKind::LBracket) && (peek(1).kind == TokKind::PipePipe ||
                                         peek(1).kind == TokKind::Pipe)) {
      // List pattern: [||] (empty) or [| p1, p2, ... |] (fixed-length).
      // Desugars to a chain of Cons constructor patterns terminated by
      // Nil(), mirroring the expression-side list-literal lowering.
      // The inside-element subpattern parser uses the standard
      // parse_pattern (which already understands ::, @, etc.); the
      // closing |] uses the same lookahead trick as the expression
      // side because the lexer doesn't tokenise |] as one symbol.
      bool is_empty_list = peek(1).kind == TokKind::PipePipe &&
                           peek(2).kind == TokKind::RBracket;
      advance(); // [
      std::vector<Pattern *> elems;
      if (is_empty_list) {
        advance(); // ||
        advance(); // ]
      } else {
        advance(); // |
        if (!(at(TokKind::Pipe) && peek(1).kind == TokKind::RBracket)) {
          elems.push_back(parse_pattern());
          while (consume(TokKind::Comma)) {
            if (at(TokKind::Pipe) && peek(1).kind == TokKind::RBracket)
              break;
            elems.push_back(parse_pattern());
          }
        }
        if (at(TokKind::Pipe) && peek(1).kind == TokKind::RBracket) {
          advance(); // |
          advance(); // ]
        } else {
          diag_.error(peek().loc, "expected |] to close list pattern");
        }
      }
      // Build Cons(p0, Cons(p1, ..., Cons(pN, Nil()))).
      Symbol nil_sym = interner_.intern("Nil");
      Symbol cons_sym = interner_.intern("Cons");
      SourceRange range{start, peek().loc};
      Pattern *acc = make_ctor_pattern(nil_sym, {}, range);
      for (size_t i = elems.size(); i > 0; i--)
        acc = make_ctor_pattern(cons_sym, {elems[i - 1], acc}, range);
      return acc;
    } else if (consume(TokKind::Kw_struct)) {
      expect(TokKind::LBrace);
      std::vector<StructPatField> fs;
      while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
        if (!at(TokKind::Ident)) {
          advance();
          continue;
        }
        StructPatField sf;
        sf.name = peek().value;
        advance();
        if (consume(TokKind::Equal))
          sf.pat = parse_pattern();
        else
          sf.pat = nullptr;
        fs.push_back(sf);
        if (!consume(TokKind::Comma))
          break;
      }
      expect(TokKind::RBrace);
      p->kind = PatKind::Struct;
      p->n_fields = u32(fs.size());
      p->fields = arena_.copy_vec(fs);
    } else {
      diag_.error(peek().loc, "expected pattern");
      p->kind = PatKind::Wildcard;
    }
    return p;
  }
};

} // namespace

File parse_file(const std::vector<Token> &tokens, u32 file_id, Arena &arena,
                Interner &interner, DiagEngine &diag) {
  Parser p(tokens, file_id, arena, interner, diag);
  return p.parse();
}

} // namespace sail
