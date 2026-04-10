#ifndef SAIL_SUPPORT_CONST_BINOP_H
#define SAIL_SUPPORT_CONST_BINOP_H

#include <string_view>

#include "support/types.h"

namespace sail {

// Apply one of the standard arith / bitwise / shift operators (Sail's
// spelling) to two already-evaluated integer constants. Returns false
// for unrecognised ops or for divide / modulo by zero.
//
// Used by sema's compile-time let-constant evaluator and by the SIR
// builder's slice-index const folder. Both walk an Expr tree and need
// the same dispatch over the integer-binop spelling.
inline bool apply_const_binop(std::string_view op, i64 a, i64 b, i64 *out) {
  if (op == "+") {
    *out = a + b;
    return true;
  }
  if (op == "-") {
    *out = a - b;
    return true;
  }
  if (op == "*") {
    *out = a * b;
    return true;
  }
  if (op == "/") {
    if (b == 0)
      return false;
    *out = a / b;
    return true;
  }
  if (op == "%") {
    if (b == 0)
      return false;
    *out = a % b;
    return true;
  }
  if (op == "&") {
    *out = a & b;
    return true;
  }
  if (op == "|") {
    *out = a | b;
    return true;
  }
  if (op == "^") {
    // In type-level expressions, `^` means exponentiation (2^n).
    // In value-level expressions, it means XOR.
    // Heuristic: if `a` is a small power of 2 (2, 4, 8, 16) and `b`
    // is small, treat as exponentiation. Otherwise, XOR.
    if (a == 2 && b >= 0 && b < 64) {
      *out = i64(1ULL << b);
      return true;
    }
    *out = a ^ b;
    return true;
  }
  if (op == "<<") {
    *out = a << b;
    return true;
  }
  if (op == ">>") {
    *out = i64(u64(a) >> b);
    return true;
  }
  if (op == ">>>") {
    *out = a >> b;
    return true;
  }
  return false;
}

} // namespace sail

#endif
