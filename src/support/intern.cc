#include "support/intern.h"

namespace sail {

Interner::Interner() {
  // Reserve id 0 as invalid.
  strings_.emplace_back("");
}

Symbol Interner::intern(std::string_view s) {
  std::string key(s);
  auto it = map_.find(key);
  if (it != map_.end()) return Symbol{it->second};
  uint32_t id = uint32_t(strings_.size());
  strings_.push_back(key);
  map_.emplace(std::move(key), id);
  return Symbol{id};
}

std::string_view Interner::str(Symbol sym) const {
  return strings_.at(sym.id);
}

}  // namespace sail
