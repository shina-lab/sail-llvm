#ifndef SAIL_CODEGEN_MANGLE_H
#define SAIL_CODEGEN_MANGLE_H

// Name mangler used by the codegen layer:
//
//   zencode       — OCaml Sail's name mangling, taken verbatim from
//                   sail2/src/lib/util.ml:561-578. Used for both .o
//                   symbol names and the C++ class API, so the two
//                   match without any bridging layer.
//
// The mangler is deterministic, side-effect-free, and only depends
// on the input string, so it lives in a header for the benefit of
// the few translation units that need it.

#include <string>
#include <string_view>

namespace sail {

// OCaml Sail's `zchar` (sail2/src/lib/util.ml:561). Maps a single
// source character to its z-encoded form. ASCII alphanumerics, `_`,
// and `z` itself have special handling — see the comment in util.ml
// for the full table. Returns a small std::string so the caller can
// glue results together with operator+=.
inline std::string zchar(char c_in) {
  unsigned char c = static_cast<unsigned char>(c_in);
  auto zc = [](unsigned char x) {
    return std::string{'z', static_cast<char>(x)};
  };
  if (c <= 41)
    return zc(c + 16);
  if (c <= 47)
    return zc(c + 23);
  if (c <= 57)
    return std::string(1, c_in); // digits 0..9
  if (c <= 64)
    return zc(c + 13);
  if (c <= 90)
    return std::string(1, c_in); // A..Z
  if (c <= 94)
    return zc(c - 13);
  if (c == 95)
    return std::string("_");
  if (c == 96)
    return zc(c - 13);
  if (c <= 121)
    return std::string(1, c_in); // a..y
  if (c == 122)
    return std::string("zz");
  if (c <= 126)
    return zc(c - 39);
  // High bytes (UTF-8 continuation, etc.) — encode the same way as
  // codes 0..41 to keep the mangler total. OCaml Sail asserts here;
  // we'd rather not crash sailc on a stray byte in a Sail name.
  return zc((c & 0x7f) + 16);
}

// `zencode_string`: prepend `z`, then z-encode every char.
inline std::string zencode(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 1);
  out += 'z';
  for (char c : s)
    out += zchar(c);
  return out;
}

} // namespace sail

#endif
