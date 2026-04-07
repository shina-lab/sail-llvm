#ifndef SAIL_SUPPORT_SOURCE_MANAGER_H
#define SAIL_SUPPORT_SOURCE_MANAGER_H

#include <cstdint>
#include <string>
#include <vector>

namespace sail {

// Packed source location: 64 bits = 24-bit file id + 40-bit byte offset.
// File id 0 is reserved for "no file".
struct SourceLoc {
  uint64_t bits = 0;
  uint32_t file() const { return bits >> 40; }
  uint64_t offset() const { return bits & ((1ull << 40) - 1); }
  static SourceLoc make(uint32_t file, uint64_t off) {
    SourceLoc l;
    l.bits = (uint64_t(file) << 40) | (off & ((1ull << 40) - 1));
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
  uint32_t load_file(const std::string &path);

  // Add an in-memory source (for tests).
  uint32_t add_memory(std::string name, std::string content);

  const std::string &path(uint32_t id) const { return files_.at(id - 1).path; }
  const std::string &text(uint32_t id) const { return files_.at(id - 1).text; }
  size_t file_count() const { return files_.size(); }

  // Convert a SourceLoc to (line, col), 1-based.
  void loc_to_line_col(SourceLoc loc, uint32_t *line, uint32_t *col) const;

private:
  struct File {
    std::string path;
    std::string text;
  };
  std::vector<File> files_;
};

}  // namespace sail

#endif
