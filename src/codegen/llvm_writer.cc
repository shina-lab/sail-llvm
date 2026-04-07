#include "codegen/llvm_writer.h"

#include <cstdio>

namespace sail {

std::string llvm_type(SType t) {
  switch (t.k) {
    case SKind::Unit: return "void";
    case SKind::Bool: return "i1";
    case SKind::FInt: {
      uint32_t w = t.width ? t.width : 64;
      if (w > 65535) w = 64;
      return "i" + std::to_string(w);
    }
    case SKind::FBits: {
      uint32_t w = t.width ? t.width : 64;
      if (w > 65535) w = 64;
      return "i" + std::to_string(w);
    }
    case SKind::Str: return "ptr";
    case SKind::Vector: {
      uint32_t n = t.width ? t.width : 1;
      SType e = (t.elems && t.n_elems > 0) ? t.elems[0] : st(SKind::FInt, 64);
      if (e.k == SKind::Unit) e = st(SKind::FInt, 64);
      return "[" + std::to_string(n) + " x " + llvm_type(e) + "]";
    }
    case SKind::Tuple: {
      // Cap the element count to a sane upper bound to defend against
      // an SType whose n_elems was corrupted by an upstream bug.
      uint32_t n = t.n_elems;
      if (n > 256) n = 0;
      if (n == 0 || t.elems == nullptr) return "{}";
      std::string s = "{";
      for (uint32_t i = 0; i < n; i++) {
        if (i) s += ", ";
        SType e = t.elems[i];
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
