#include "driver/diag.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

namespace sail {

// ANSI escape sequences for the diagnostic header / caret styling.
// Empty when colors are disabled so the same printf paths produce
// plain output. Colors are on iff stderr is a TTY and the NO_COLOR
// env var (https://no-color.org) is unset; both checks happen once
// at first use of print_all and the result is cached.
namespace {
struct ColorScheme {
  const char *reset;
  const char *bold;
  const char *red;
  const char *cyan;
  const char *green;
};

const ColorScheme &color_scheme() {
  static ColorScheme s = [] {
    bool on = ::isatty(fileno(stderr)) && std::getenv("NO_COLOR") == nullptr;
    if (!on)
      return ColorScheme{"", "", "", "", ""};
    return ColorScheme{
        "\033[0m",   // reset
        "\033[1m",   // bold
        "\033[31m",  // red
        "\033[36m",  // cyan
        "\033[32m",  // green
    };
  }();
  return s;
}
} // namespace

// Estimate the length of the token starting at `off` in `text` so
// the caret line can underline the whole token instead of pointing
// at just its first column. This is a syntactic approximation —
// we don't have access to the lexer's tokenization here, so we
// classify by the first character and walk forward by the same
// rule the lexer would use:
//
//   - Identifier-like: [A-Za-z_][A-Za-z0-9_']*
//   - Numeric: [0-9][0-9A-Fa-fxXbBoO_.]*
//   - Anything else: 1 char
//
// Underestimating is safe (the caret just gets shorter); over-
// estimating across token boundaries is the failure mode to
// avoid, so we err on the conservative side and stop at any
// character that clearly can't be inside a single token.
static u32 token_length_at(const std::string &text, size_t off) {
  if (off >= text.size())
    return 1;
  unsigned char c = static_cast<unsigned char>(text[off]);
  auto is_ident_start = [](unsigned char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
  };
  auto is_ident_cont = [](unsigned char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') || ch == '_' || ch == '\'';
  };
  auto is_num_cont = [](unsigned char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
           (ch >= 'A' && ch <= 'F') || ch == 'x' || ch == 'X' || ch == 'b' ||
           ch == 'B' || ch == 'o' || ch == 'O' || ch == '_' || ch == '.';
  };
  if (is_ident_start(c)) {
    size_t end = off + 1;
    while (end < text.size() && is_ident_cont((unsigned char)text[end]))
      end++;
    return u32(end - off);
  }
  if (c >= '0' && c <= '9') {
    size_t end = off + 1;
    while (end < text.size() && is_num_cont((unsigned char)text[end]))
      end++;
    return u32(end - off);
  }
  return 1;
}

// Print the source line containing `loc` followed by a caret line
// underlining the token at `col`. Skipped silently if anything
// looks off (file id out of range, byte offset past end, missing
// newline at EOF, etc.) so the caller still gets the message +
// location header.
static void print_source_snippet(const SourceManager &sm, SourceLoc loc,
                                 u32 col) {
  if (!loc.valid())
    return;
  if (loc.file() == 0 || loc.file() > sm.file_count())
    return;
  const std::string &text = sm.text(loc.file());
  u64 off = loc.offset();
  if (off > text.size())
    return;
  // Walk back to the start of the line.
  size_t line_start = size_t(off);
  while (line_start > 0 && text[line_start - 1] != '\n')
    line_start--;
  size_t line_end = size_t(off);
  while (line_end < text.size() && text[line_end] != '\n')
    line_end++;
  std::string line(text.data() + line_start, line_end - line_start);
  std::fprintf(stderr, "  %s\n", line.c_str());
  // Caret line: 2 spaces (the indent above) + (col - 1) spaces +
  // a run of `^` covering the whole token. The carets are colored
  // (green) when colors are on, so the user's eye lands on the
  // span instead of scanning the digits.
  const ColorScheme &c = color_scheme();
  std::string indent(2, ' ');
  if (col >= 1)
    indent.append(col - 1, ' ');
  u32 len = token_length_at(text, size_t(off));
  // Clamp to the remaining line so a botched length doesn't blow
  // past the end of the rendered line.
  size_t line_remaining = line_end - off;
  if (len > line_remaining)
    len = u32(line_remaining);
  if (len < 1)
    len = 1;
  std::string carets(len, '^');
  std::fprintf(stderr, "%s%s%s%s\n", indent.c_str(), c.green, carets.c_str(),
               c.reset);
}

// Print one Diagnostic line. Shared between the primary error and
// each note — the only differences are the label, the color, and
// (for the primary) the trailing source snippet handled by the
// caller.
static void print_header(const SourceManager &sm, SourceLoc loc,
                         const char *label, const char *label_color,
                         const std::string &message) {
  const ColorScheme &c = color_scheme();
  if (loc.valid()) {
    u32 line = 0, col = 0;
    sm.loc_to_line_col(loc, &line, &col);
    std::fprintf(stderr, "%s%s:%u:%u:%s %s%s%s: %s%s%s\n",
                 c.bold, sm.path(loc.file()).c_str(), line, col, c.reset,
                 label_color, label, c.reset,
                 c.bold, message.c_str(), c.reset);
  } else {
    std::fprintf(stderr, "%s%s%s: %s\n", label_color, label, c.reset,
                 message.c_str());
  }
}

// After this many errors a single pipeline stage is almost
// certainly drowning the user in cascade. Stop printing further
// primary diagnostics and emit a single tail line summarizing how
// many were suppressed. The first N still show in full, with all
// of their note spans, so the user has the most context for the
// likely root cause.
//
// Default is 20; the SAIL_ERROR_CAP env var overrides it (set to
// 0 to disable the cap entirely). Resolved once at first call to
// print_all and cached.
static size_t error_cap() {
  static size_t cap = [] {
    if (const char *env = std::getenv("SAIL_ERROR_CAP")) {
      char *end = nullptr;
      unsigned long v = std::strtoul(env, &end, 10);
      if (end != env)
        return size_t(v);
    }
    return size_t(20);
  }();
  return cap;
}

void DiagEngine::print_all() const {
  const ColorScheme &c = color_scheme();
  size_t cap = error_cap();
  size_t shown = 0;
  for (const auto &d : diags_) {
    if (cap != 0 && shown >= cap)
      break;
    shown++;
    print_header(*sm_, d.loc, "error", c.red, d.message);
    if (d.loc.valid()) {
      u32 line = 0, col = 0;
      sm_->loc_to_line_col(d.loc, &line, &col);
      print_source_snippet(*sm_, d.loc, col);
    }
    // Secondary spans. Same shape as the primary, labeled `note:`
    // and colored cyan instead of red. Skipped (header-only) when
    // the note has no valid loc.
    for (const auto &n : d.notes) {
      print_header(*sm_, n.loc, "note", c.cyan, n.message);
      if (n.loc.valid()) {
        u32 line = 0, col = 0;
        sm_->loc_to_line_col(n.loc, &line, &col);
        print_source_snippet(*sm_, n.loc, col);
      }
    }
  }
  if (diags_.size() > shown) {
    std::fprintf(stderr,
                 "%serror%s: %zu more error(s) suppressed; fix the "
                 "ones above and re-run\n",
                 c.red, c.reset, diags_.size() - shown);
  }
}

} // namespace sail
