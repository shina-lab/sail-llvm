#ifndef SAIL_SUPPORT_EDIT_DISTANCE_H
#define SAIL_SUPPORT_EDIT_DISTANCE_H

#include <algorithm>
#include <string_view>
#include <vector>

#include "support/intern.h"
#include "support/types.h"

namespace sail {

// Levenshtein edit distance with an early-out at `cap`. Returns
// `cap + 1` once any row's minimum exceeds the threshold so the
// "did you mean?" search can skip distant candidates without
// computing the full matrix. Capped at u32 because we only ever
// suggest names within a small distance (<= 2).
inline u32 edit_distance(std::string_view a, std::string_view b, u32 cap) {
  if (a == b)
    return 0;
  // Difference in length is a lower bound on the distance — bail
  // immediately when even that exceeds the cap.
  size_t la = a.size(), lb = b.size();
  size_t diff = la > lb ? la - lb : lb - la;
  if (diff > cap)
    return cap + 1;
  // Two-row DP. Standard algorithm; nothing fancy.
  std::vector<u32> prev(lb + 1), cur(lb + 1);
  for (size_t j = 0; j <= lb; j++)
    prev[j] = u32(j);
  for (size_t i = 1; i <= la; i++) {
    cur[0] = u32(i);
    u32 row_min = cur[0];
    for (size_t j = 1; j <= lb; j++) {
      u32 ins = cur[j - 1] + 1;
      u32 del = prev[j] + 1;
      u32 sub = prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
      cur[j] = std::min({ins, del, sub});
      if (cur[j] < row_min)
        row_min = cur[j];
    }
    if (row_min > cap)
      return cap + 1;
    prev.swap(cur);
  }
  return prev[lb];
}

// Default edit-distance cap for "did you mean" lookups: scales with
// name length so a 2-char name like `'n` doesn't get matched to `x`
// at distance 2 (which would be a useless suggestion). Mirrors
// clang's heuristic: max(1, min(len/3, 2)).
inline u32 default_typo_cap(std::string_view name) {
  u32 third = u32(name.size() / 3);
  u32 capped = third < 2 ? third : 2;
  return capped < 1 ? 1 : capped;
}

// Find the closest entry in [begin, end) to `name` by Levenshtein
// distance, returning the candidate id when it's within `cap` and
// strictly closer than every other; returns 0 (invalid Symbol id)
// when nothing's close enough or there's a tie at the best
// distance. Generic over the iterator and a `get` callable that
// extracts a Symbol id from each element so the same helper can
// scan a name vector, an unordered_map keyed by id, etc. The cap
// defaults to default_typo_cap(name) when omitted.
template <typename It, typename Get>
u32 nearest_match(std::string_view name, It begin, It end, Get get,
                  Interner &interner, u32 cap) {
  u32 best_id = 0;
  u32 best_dist = cap + 1;
  bool tie = false;
  for (It it = begin; it != end; ++it) {
    u32 cand_id = get(*it);
    if (!cand_id)
      continue;
    u32 d = edit_distance(name, interner.str(Symbol{cand_id}), cap);
    if (d < best_dist) {
      best_dist = d;
      best_id = cand_id;
      tie = false;
    } else if (d == best_dist) {
      tie = true;
    }
  }
  if (tie)
    return 0;
  return best_dist <= cap ? best_id : 0;
}

// Length-aware overload — uses default_typo_cap.
template <typename It, typename Get>
u32 nearest_match(std::string_view name, It begin, It end, Get get,
                  Interner &interner) {
  return nearest_match(name, begin, end, get, interner,
                       default_typo_cap(name));
}

} // namespace sail

#endif
