#include "driver/diag.h"

#include <cstdio>
#include <string>

namespace sail {

// Print the source line containing `loc` followed by a caret line
// pointing at the column. Skipped silently if anything looks off
// (file id out of range, byte offset past end, missing newline at
// EOF, etc.) so the caller still gets the message + location header.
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
  // Caret line: 2 spaces (the indent above) + (col - 1) spaces + ^.
  std::string caret(2, ' ');
  if (col >= 1)
    caret.append(col - 1, ' ');
  caret.push_back('^');
  std::fprintf(stderr, "%s\n", caret.c_str());
}

void DiagEngine::print_all() const {
  for (const auto &d : diags_) {
    if (d.loc.valid()) {
      u32 line = 0, col = 0;
      sm_->loc_to_line_col(d.loc, &line, &col);
      std::fprintf(stderr, "%s:%u:%u: error: %s\n",
                   sm_->path(d.loc.file()).c_str(), line, col,
                   d.message.c_str());
      print_source_snippet(*sm_, d.loc, col);
    } else {
      std::fprintf(stderr, "error: %s\n", d.message.c_str());
    }
    // Secondary spans. Print each with the same file:line:col + caret
    // shape as the primary, just labeled `note:` instead of `error:`.
    // Skipped (header-only) when the note has no valid loc.
    for (const auto &n : d.notes) {
      if (n.loc.valid()) {
        u32 line = 0, col = 0;
        sm_->loc_to_line_col(n.loc, &line, &col);
        std::fprintf(stderr, "%s:%u:%u: note: %s\n",
                     sm_->path(n.loc.file()).c_str(), line, col,
                     n.message.c_str());
        print_source_snippet(*sm_, n.loc, col);
      } else {
        std::fprintf(stderr, "note: %s\n", n.message.c_str());
      }
    }
  }
}

} // namespace sail
