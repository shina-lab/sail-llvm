#ifndef SAIL_SUPPORT_SOURCE_MANAGER_H
#define SAIL_SUPPORT_SOURCE_MANAGER_H

#include <cstdint>
#include <string>
#include <vector>

#include "support/types.h"

namespace sail {

// Packed source location: 64 bits = 24-bit file id + 40-bit byte offset.
// File id 0 is reserved for "no file".
struct SourceLoc {
  u64 bits = 0;
  u32 file() const { return bits >> 40; }
  u64 offset() const { return bits & ((1ull << 40) - 1); }
  static SourceLoc make(u32 file, u64 off) {
    SourceLoc l;
    l.bits = (u64(file) << 40) | (off & ((1ull << 40) - 1));
    return l;
  }
  bool valid() const { return file() != 0; }
};

struct SourceRange {
  SourceLoc begin, end;
};

// Owns the contents of all loaded source files.
class SourceManager {
public:
  // Returns a file id (>=1). Reads the file from disk; on failure returns 0.
  u32 load_file(const std::string &path);

  // Add an in-memory source (for tests).
  u32 add_memory(std::string name, std::string content);

  const std::string &path(u32 id) const { return files_.at(id - 1).path; }
  const std::string &text(u32 id) const { return files_.at(id - 1).text; }
  size_t file_count() const { return files_.size(); }

  // Convert a SourceLoc to (line, col), 1-based.
  void loc_to_line_col(SourceLoc loc, u32 *line, u32 *col) const;

private:
  struct File {
    std::string path;
    std::string text;
  };
  std::vector<File> files_;
};

}  // namespace sail

#endif
