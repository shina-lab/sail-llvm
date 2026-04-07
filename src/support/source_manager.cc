#include "support/source_manager.h"

#include <fstream>
#include <sstream>

namespace sail {

uint32_t SourceManager::load_file(const std::string &path) {
  std::ifstream f(path, std::ios::in | std::ios::binary);
  if (!f) return 0;
  std::ostringstream ss;
  ss << f.rdbuf();
  files_.push_back(File{path, ss.str()});
  return uint32_t(files_.size());
}

uint32_t SourceManager::add_memory(std::string name, std::string content) {
  files_.push_back(File{std::move(name), std::move(content)});
  return uint32_t(files_.size());
}

void SourceManager::loc_to_line_col(SourceLoc loc, uint32_t *line,
                                    uint32_t *col) const {
  *line = 1;
  *col = 1;
  if (!loc.valid()) return;
  const std::string &t = text(loc.file());
  uint64_t off = loc.offset();
  if (off > t.size()) off = t.size();
  for (uint64_t i = 0; i < off; i++) {
    if (t[i] == '\n') {
      (*line)++;
      *col = 1;
    } else {
      (*col)++;
    }
  }
}

}  // namespace sail
