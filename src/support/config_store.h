#ifndef SAIL_SUPPORT_CONFIG_STORE_H
#define SAIL_SUPPORT_CONFIG_STORE_H

#include <string>
#include <string_view>
#include <unordered_map>

#include "support/types.h"

namespace sail {

// Compile-time integer constants supplied via `-D key=value` on the sailc
// command line. Populated by the driver; read by sema (for type-level
// const-eval of `config path.key`) and by SIR build (for value-position
// uses of the same). An empty store is valid — only programs that use the
// `config` keyword reach a lookup, and those programs must supply the
// corresponding -D flags.
struct ConfigStore {
  std::unordered_map<std::string, i64> values;

  bool lookup(std::string_view key, i64 *out) const {
    auto it = values.find(std::string(key));
    if (it == values.end())
      return false;
    *out = it->second;
    return true;
  }
};

} // namespace sail

#endif
