// Minimal Sail .sail_project parser.
//
// Format example:
//
//   prelude {
//     files
//       prelude.sail,
//   }
//
//   core {
//     requires prelude
//
//     files
//       core_types.sail,
//       extern.sail,
//   }
//
// We collect file paths in topological order: groups that `requires`
// other groups come after their dependencies. Within a group, files are
// in declaration order.

#include "driver/project_file.h"

#include <cctype>
#include <fstream>
#include <functional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace sail {

namespace {

struct Group {
  std::string name;
  std::vector<std::string> requires_;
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

  // Read an identifier or filename token. A filename may include `.`, `/`,
  // `_`, `-`, alphanumerics. Stops at whitespace, ',', '{', '}'.
  std::string token() {
    skip();
    size_t start = pos_;
    while (pos_ < src_.size()) {
      char c = src_[pos_];
      if (std::isspace(static_cast<unsigned char>(c)))
        break;
      if (c == ',' || c == '{' || c == '}')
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

  while (!lex.eof()) {
    std::string name = lex.token();
    if (name.empty())
      break;
    if (!lex.match('{')) {
      if (error)
        *error = "expected '{' after group name '" + name + "'";
      return false;
    }
    Group g;
    g.name = name;
    while (lex.peek() != '}' && !lex.eof()) {
      std::string kw = lex.token();
      if (kw == "requires") {
        // requires a, b, c
        while (true) {
          std::string r = lex.token();
          if (r.empty())
            break;
          g.requires_.push_back(r);
          if (!lex.match(','))
            break;
        }
      } else if (kw == "files") {
        while (true) {
          std::string f = lex.token();
          if (f.empty())
            break;
          g.files.push_back(f);
          if (!lex.match(','))
            break;
        }
      } else if (kw == "directory") {
        // directory <name> — record but ignore for the file list.
        (void)lex.token();
      } else if (kw.empty()) {
        break;
      } else {
        // Unknown stanza — skip to next semicolon or comma.
        while (lex.peek() != ',' && lex.peek() != '}' && !lex.eof())
          lex.token();
      }
    }
    if (!lex.match('}')) {
      if (error)
        *error = "expected '}' to close group '" + name + "'";
      return false;
    }
    by_name[g.name] = groups.size();
    groups.push_back(std::move(g));
  }

  // Topological sort over `requires`.
  std::vector<size_t> order;
  std::unordered_set<size_t> visited;
  std::function<void(size_t)> visit = [&](size_t i) {
    if (visited.count(i))
      return;
    visited.insert(i);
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
