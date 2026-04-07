#include "codegen/llvm_writer.h"

#include <cstdio>

namespace sail {

std::string llvm_type(SType t) {
  switch (t.k) {
    case SKind::Unit: return "void";
    case SKind::Bool: return "i1";
    case SKind::FInt: {
      char buf[16];
      std::snprintf(buf, sizeof(buf), "i%u", t.width ? t.width : 64);
      return buf;
    }
    case SKind::FBits: {
      // LLVM rejects i0; default unknown widths to i64.
      uint32_t w = t.width ? t.width : 64;
      char buf[16];
      std::snprintf(buf, sizeof(buf), "i%u", w);
      return buf;
    }
    case SKind::Str: return "ptr";
    case SKind::Tuple: {
      std::string s = "{";
      for (uint32_t i = 0; i < t.n_elems; i++) {
        if (i) s += ", ";
        SType e = t.elems[i];
        // Replace Unit elements with i64 placeholders so the struct
        // is well-formed (LLVM forbids void in aggregates).
        if (e.k == SKind::Unit) e = st(SKind::FInt, 64);
        s += llvm_type(e);
      }
      s += "}";
      return s;
    }
  }
  return "void";
}

void llvm_emit_string_literal(std::string &out, std::string_view bytes) {
  out += '"';
  for (unsigned char c : bytes) {
    if (c == '"' || c == '\\' || c < 0x20 || c >= 0x7f) {
      char buf[8];
      std::snprintf(buf, sizeof(buf), "\\%02X", c);
      out += buf;
    } else {
      out += char(c);
    }
  }
  out += '"';
}

}  // namespace sail
