#ifndef SAIL_SUPPORT_TYPES_H
#define SAIL_SUPPORT_TYPES_H

#include <cstdint>

namespace sail {

// Short fixed-width integer aliases. Pulled into every source file
// transitively (the lowest-level support headers all include this),
// so the rest of the codebase can use `i32` / `u64` etc. instead of
// the standard `int32_t` / `uint64_t` typedefs. The semantics are
// exactly the cstdint typedefs.
using i8 = ::int8_t;
using i16 = ::int16_t;
using i32 = ::int32_t;
using i64 = ::int64_t;
using u8 = ::uint8_t;
using u16 = ::uint16_t;
using u32 = ::uint32_t;
using u64 = ::uint64_t;

}  // namespace sail

#endif
