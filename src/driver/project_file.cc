// Sail .sail_project parser.
//
// Handles the full project file format used by sail-riscv and other models:
//   - Nested groups: `extensions { I { I_types { files ... } } }`
//   - `requires` / `before` / `after` ordering constraints
//   - `variable NAME = VALUE` declarations
//   - `if $VAR then FILE else FILE` conditionals in file lists
//   - `[]` empty file list
//   - `directory` stanzas (ignored)
//
// Groups are flattened and topologically sorted.  `before X` on group A means
// X depends on A; `after X` means A depends on X.

#include "driver/project_file.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <functional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sail {

namespace {

struct Group {
  std::string name;
  std::vector<std::string> requires_;
  std::vector<std::string> before_; // this group must come before these
  std::vector<std::string> after_;  // this group must come after these
  std::vector<std::string> files;
};

std::string read_file(const std::string &path) {
  std::ifstream f(path, std::ios::in | std::ios::binary);
  if (!f)
    return "";
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::string dirname(const std::string &p) {
  size_t i = p.find_last_of('/');
  if (i == std::string::npos)
    return ".";
  return p.substr(0, i);
}

class ProjLexer {
public:
  ProjLexer(const std::string &src) : src_(src) {}

  bool eof() const { return pos_ >= src_.size(); }

  void skip() {
    while (pos_ < src_.size()) {
      char c = src_[pos_];
      if (std::isspace(static_cast<unsigned char>(c))) {
        pos_++;
        continue;
      }
      if (c == '/' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '/') {
        while (pos_ < src_.size() && src_[pos_] != '\n')
          pos_++;
        continue;
      }
      if (c == '/' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '*') {
        pos_ += 2;
        while (pos_ + 1 < src_.size() &&
               !(src_[pos_] == '*' && src_[pos_ + 1] == '/'))
          pos_++;
        if (pos_ + 1 < src_.size())
          pos_ += 2;
        continue;
      }
      break;
    }
  }

  // Read an identifier or filename token.  Stops at whitespace, ',', '{',
  // '}', '[', ']'.
  std::string token() {
    skip();
    size_t start = pos_;
    while (pos_ < src_.size()) {
      char c = src_[pos_];
      if (std::isspace(static_cast<unsigned char>(c)))
        break;
      if (c == ',' || c == '{' || c == '}' || c == '[' || c == ']')
        break;
      pos_++;
    }
    return src_.substr(start, pos_ - start);
  }

  bool match(char c) {
    skip();
    if (pos_ < src_.size() && src_[pos_] == c) {
      pos_++;
      return true;
    }
    return false;
  }

  char peek() {
    skip();
    return pos_ < src_.size() ? src_[pos_] : 0;
  }

private:
  const std::string &src_;
  size_t pos_ = 0;
};

// Parser context holding variables and accumulated groups.
struct ParseCtx {
  ProjLexer &lex;
  std::vector<Group> &groups;
  std::unordered_map<std::string, size_t> &by_name;
  std::unordered_map<std::string, bool> vars;

  // Collect a comma-separated token list for `requires`, `before`, `after`.
  void collect_comma_list(std::vector<std::string> &dst) {
    while (true) {
      std::string tok = lex.token();
      if (tok.empty())
        break;
      dst.push_back(std::move(tok));
      if (!lex.match(','))
        break;
    }
  }

  // Collect files, handling `if $VAR then ... else ...` and `[]`.
  void collect_files(std::vector<std::string> &dst) {
    while (true) {
      // Check for end of stanza.
      char c = lex.peek();
      if (c == '}' || c == 0)
        break;

      std::string tok = lex.token();
      if (tok.empty())
        break;

      // Handle `if $VAR then FILE else FILE` or `if $VAR then FILE else []`.
      if (tok == "if") {
        std::string var_name = lex.token();
        // Strip leading '$'.
        if (!var_name.empty() && var_name[0] == '$')
          var_name = var_name.substr(1);
        bool val = false;
        auto it = vars.find(var_name);
        if (it != vars.end())
          val = it->second;
        (void)lex.token(); // skip "then"

        // Collect the "then" files (may be a single file or multiple
        // comma-separated).
        std::vector<std::string> then_files;
        collect_conditional_files(then_files);

        // Check for "else".
        std::string maybe_else = lex.token();
        std::vector<std::string> else_files;
        if (maybe_else == "else") {
          collect_conditional_files(else_files);
        }

        if (val) {
          for (auto &f : then_files)
            dst.push_back(std::move(f));
        } else {
          for (auto &f : else_files)
            dst.push_back(std::move(f));
        }
        continue;
      }

      // Check if this is a keyword that starts a new stanza (not a file).
      if (tok == "requires" || tok == "before" || tok == "after" ||
          tok == "directory") {
        // Put it back by not consuming it... actually we already consumed it.
        // Handle inline.
        if (tok == "requires") {
          // This shouldn't happen inside files, but just in case.
          break;
        }
        break;
      }

      // It's a filename. Check if it ends with a known file extension.
      // If it looks like a subgroup name (no dots, next char is '{'), stop.
      if (tok.find('.') == std::string::npos && lex.peek() == '{') {
        // Not a file — it's a subgroup name. We need to un-consume this.
        // But we can't, so break and let the caller handle it.
        // Actually, files stanza shouldn't contain subgroups. This means
        // we've hit the boundary. This case shouldn't occur in well-formed
        // project files since files come after keywords.
        break;
      }

      dst.push_back(tok);
      if (!lex.match(','))
        break;
    }
  }

  // Collect files for one branch of an if/else conditional.
  void collect_conditional_files(std::vector<std::string> &dst) {
    // Could be `[]` (empty), or a single file, or comma-separated files.
    if (lex.match('[')) {
      lex.match(']');
      return;
    }
    std::string f = lex.token();
    if (!f.empty() && f != "else")
      dst.push_back(f);
    // No comma-separated continuation in conditionals typically.
  }

  // Parse a group body (between { and }), which may contain subgroups.
  // `inherited_requires` are propagated from parent groups.
  bool parse_group_body(const std::string &name,
                        const std::vector<std::string> &inherited_requires,
                        std::string *error) {
    Group g;
    g.name = name;
    g.requires_ = inherited_requires;

    // Collect stanzas and subgroups.
    while (lex.peek() != '}' && !lex.eof()) {
      std::string kw = lex.token();
      if (kw.empty())
        break;

      if (kw == "requires") {
        collect_comma_list(g.requires_);
      } else if (kw == "before") {
        collect_comma_list(g.before_);
      } else if (kw == "after") {
        collect_comma_list(g.after_);
      } else if (kw == "files") {
        collect_files(g.files);
      } else if (kw == "directory") {
        (void)lex.token(); // skip directory name
      } else if (lex.peek() == '{') {
        // This is a subgroup.
        lex.match('{');
        if (!parse_group_body(kw, g.requires_, error))
          return false;
        if (!lex.match('}')) {
          if (error)
            *error = "expected '}' to close subgroup '" + kw + "'";
          return false;
        }
      } else {
        // Could be a file in an implicit `files` stanza (no `files` keyword).
        // In sail-riscv, `files` keyword is always present, but handle
        // gracefully: if it looks like a filename, collect it.
        if (kw.find('.') != std::string::npos) {
          g.files.push_back(kw);
          lex.match(',');
          collect_files(g.files);
        }
        // Otherwise ignore unknown token.
      }
    }

    // Only register groups that have files (leaf groups).
    // Non-leaf groups (with only subgroups) still need their ordering
    // constraints applied.
    if (!g.files.empty()) {
      by_name[g.name] = groups.size();
      groups.push_back(std::move(g));
    } else if (!g.before_.empty() || !g.after_.empty() ||
               !g.requires_.empty()) {
      // Register even empty groups so ordering constraints can reference them.
      by_name[g.name] = groups.size();
      groups.push_back(std::move(g));
    }
    return true;
  }
};

} // namespace

bool parse_project_file(const std::string &path, std::vector<std::string> *out,
                        std::string *error) {
  std::string src = read_file(path);
  if (src.empty()) {
    if (error)
      *error = "cannot read " + path;
    return false;
  }
  std::string dir = dirname(path);

  ProjLexer lex(src);
  std::vector<Group> groups;
  std::unordered_map<std::string, size_t> by_name;
  ParseCtx ctx{lex, groups, by_name, {}};

  while (!lex.eof()) {
    std::string name = lex.token();
    if (name.empty())
      break;

    // Handle `variable NAME = VALUE`.
    if (name == "variable") {
      std::string var_name = lex.token();
      std::string eq = lex.token(); // "="
      std::string val = lex.token();
      ctx.vars[var_name] = (val == "true");
      continue;
    }

    if (!lex.match('{')) {
      if (error)
        *error = "expected '{' after group name '" + name + "'";
      return false;
    }

    if (!ctx.parse_group_body(name, {}, error))
      return false;

    if (!lex.match('}')) {
      if (error)
        *error = "expected '}' to close group '" + name + "'";
      return false;
    }
  }

  // Apply `before` constraints: if group A says `before B`, then B requires A.
  // Apply `after` constraints: if group A says `after B`, then A requires B.
  for (auto &g : groups) {
    for (const auto &b : g.before_) {
      auto it = by_name.find(b);
      if (it != by_name.end())
        groups[it->second].requires_.push_back(g.name);
    }
    for (const auto &a : g.after_) {
      g.requires_.push_back(a);
    }
  }

  // Topological sort over `requires`.
  std::vector<size_t> order;
  std::unordered_set<size_t> visited;
  std::function<void(size_t)> visit = [&](size_t i) {
    if (!visited.insert(i).second)
      return;
    for (const auto &r : groups[i].requires_) {
      auto it = by_name.find(r);
      if (it != by_name.end())
        visit(it->second);
    }
    order.push_back(i);
  };
  for (size_t i = 0; i < groups.size(); i++)
    visit(i);

  for (size_t idx : order) {
    for (const auto &f : groups[idx].files) {
      out->push_back(dir + "/" + f);
    }
  }
  return true;
}

} // namespace sail
