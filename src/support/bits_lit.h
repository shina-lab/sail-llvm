#ifndef SAIL_SUPPORT_BITS_LIT_H
#define SAIL_SUPPORT_BITS_LIT_H

#include <string_view>
#include <vector>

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

// The scalar result contains the low 128 bits. Callers that need the
// full literal can also request its 64-bit words, least significant first.
inline BitsLitVal parse_bits_literal(std::string_view text,
                                     std::vector<u64> *words = nullptr) {
  BitsLitVal r{0, 0};
  if (words)
    words->clear();
  if (text.size() < 2 || text[0] != '0')
    return r;
  bool hex = text[1] == 'x' || text[1] == 'X';
  if (!hex && text[1] != 'b' && text[1] != 'B')
    return r;
  for (size_t i = text.size(); i > 2; --i) {
    char c = text[i - 1];
    unsigned d;
    if (c >= '0' && c <= (hex ? '9' : '1'))
      d = c - '0';
    else if (hex && c >= 'a' && c <= 'f')
      d = 10 + c - 'a';
    else if (hex && c >= 'A' && c <= 'F')
      d = 10 + c - 'A';
    else
      continue;
    if (r.width < 128)
      r.value |= static_cast<unsigned __int128>(d) << r.width;
    if (words) {
      if (r.width % 64 == 0)
        words->push_back(0);
      words->back() |= u64(d) << (r.width % 64);
    }
    r.width += hex ? 4 : 1;
  }
  return r;
}

} // namespace sail

#endif
