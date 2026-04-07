#ifndef SAIL_SUPPORT_INTERN_H
#define SAIL_SUPPORT_INTERN_H

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sail {

// 32-bit interned identifier id. 0 = invalid.
struct Symbol {
  uint32_t id = 0;
  bool valid() const { return id != 0; }
  bool operator==(Symbol o) const { return id == o.id; }
  bool operator!=(Symbol o) const { return id != o.id; }
};

// String interner. Phase 1 single-threaded; we'll add sharded TBB version later.
class Interner {
public:
  Interner();
  Symbol intern(std::string_view s);
  std::string_view str(Symbol sym) const;
  size_t size() const { return strings_.size(); }

private:
  std::vector<std::string> strings_;
  std::unordered_map<std::string, uint32_t> map_;
};

}  // namespace sail

namespace std {
template <> struct hash<sail::Symbol> {
  size_t operator()(sail::Symbol s) const noexcept { return s.id; }
};
}  // namespace std

#endif
