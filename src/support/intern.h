#ifndef SAIL_SUPPORT_INTERN_H
#define SAIL_SUPPORT_INTERN_H

#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "support/types.h"

namespace sail {

// 32-bit interned identifier id. 0 = invalid.
struct Symbol {
  u32 id = 0;
  bool valid() const { return id != 0; }
  bool operator==(Symbol o) const { return id == o.id; }
  bool operator!=(Symbol o) const { return id != o.id; }
};

// Thread-safe string interner. Phase 2 uses a single mutex; will be
// sharded if profiling shows contention. The string vector is grown
// monotonically so reads after the lookup are safe even from other
// threads as long as inserts are mutex-protected.
class Interner {
public:
  Interner();
  Symbol intern(std::string_view s);
  std::string_view str(Symbol sym) const;
  size_t size() const;

private:
  mutable std::mutex mu_;
  // deque so push_back doesn't invalidate references to existing strings.
  std::deque<std::string> strings_;
  std::unordered_map<std::string, u32> map_;
};

}  // namespace sail

namespace std {
template <> struct hash<sail::Symbol> {
  size_t operator()(sail::Symbol s) const noexcept { return s.id; }
};
}  // namespace std

#endif
