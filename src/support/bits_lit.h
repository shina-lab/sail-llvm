#ifndef SAIL_SUPPORT_BITS_LIT_H
#define SAIL_SUPPORT_BITS_LIT_H

#include <string_view>

#include "support/types.h"

namespace sail {

// Decoded form of a Sail bits literal's source text.
//
// Sail spells fixed-width bitvectors as `0x...` (hex, 4 bits per
// digit) or `0b...` (binary, 1 bit per digit). The lexer keeps the
// raw text; this helper turns it into the integer value plus the
// number of bits the literal denotes. Underscores are stripped.
// Anything else (empty / no `0x|0b` prefix / unrecognised digits)
// yields `{0, 0}`.
struct BitsLitVal {
  unsigned __int128 value;
  u32 width;
};

inline BitsLitVal parse_bits_literal(std::string_view text) {
  BitsLitVal r{0, 0};
  if (text.size() < 2 || text[0] != '0')
    return r;
  if (text[1] == 'x' || text[1] == 'X') {
    for (size_t i = 2; i < text.size(); i++) {
      char c = text[i];
      if (c == '_')
        continue;
      int d;
      if (c >= '0' && c <= '9')
        d = c - '0';
      else if (c >= 'a' && c <= 'f')
        d = 10 + c - 'a';
      else if (c >= 'A' && c <= 'F')
        d = 10 + c - 'A';
      else
        continue;
      r.value = (r.value << 4) | static_cast<unsigned __int128>(d);
      r.width += 4;
    }
    return r;
  }
  if (text[1] == 'b' || text[1] == 'B') {
    for (size_t i = 2; i < text.size(); i++) {
      char c = text[i];
      if (c == '_')
        continue;
      if (c != '0' && c != '1')
        continue;
      r.value = (r.value << 1) | static_cast<unsigned __int128>(c - '0');
      r.width += 1;
    }
    return r;
  }
  return r;
}

} // namespace sail

#endif
