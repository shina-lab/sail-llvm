#include "support/source_manager.h"

#include <fstream>
#include <sstream>

namespace sail {

u32 SourceManager::load_file(const std::string &path) {
  std::ifstream f(path, std::ios::in | std::ios::binary);
  if (!f) return 0;
  std::ostringstream ss;
  ss << f.rdbuf();
  files_.push_back(File{path, ss.str()});
  return u32(files_.size());
}

u32 SourceManager::add_memory(std::string name, std::string content) {
  files_.push_back(File{std::move(name), std::move(content)});
  return u32(files_.size());
}

void SourceManager::loc_to_line_col(SourceLoc loc, u32 *line,
                                    u32 *col) const {
  *line = 1;
  *col = 1;
  if (!loc.valid()) return;
  const std::string &t = text(loc.file());
  u64 off = loc.offset();
  if (off > t.size()) off = t.size();
  for (u64 i = 0; i < off; i++) {
    if (t[i] == '\n') {
      (*line)++;
      *col = 1;
    } else {
      (*col)++;
    }
  }
}

}  // namespace sail
