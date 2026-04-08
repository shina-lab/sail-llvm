#ifndef SAIL_SUPPORT_ARENA_H
#define SAIL_SUPPORT_ARENA_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>
#include <vector>

namespace sail {

// Bump-pointer arena. Allocations live until the arena is destroyed.
// Trivially-destructible objects only.
class Arena {
public:
  Arena() = default;
  Arena(const Arena &) = delete;
  Arena &operator=(const Arena &) = delete;
  ~Arena() {
    for (void *b : blocks_)
      std::free(b);
  }

  void *allocate(size_t size, size_t align) {
    size_t cur = (reinterpret_cast<uintptr_t>(ptr_) + align - 1) & ~(align - 1);
    if (cur + size > reinterpret_cast<uintptr_t>(end_)) {
      grow(size + align);
      cur = (reinterpret_cast<uintptr_t>(ptr_) + align - 1) & ~(align - 1);
    }
    ptr_ = reinterpret_cast<char *>(cur + size);
    return reinterpret_cast<void *>(cur);
  }

  template <class T, class... Args> T *make(Args &&...args) {
    static_assert(std::is_trivially_destructible_v<T>,
                  "Arena objects must be trivially destructible");
    void *p = allocate(sizeof(T), alignof(T));
    return new (p) T(std::forward<Args>(args)...);
  }

  // Allocate an array of N copies of `value` (or default-constructed).
  template <class T> T *make_array(size_t n) {
    static_assert(std::is_trivially_destructible_v<T>);
    void *p = allocate(sizeof(T) * n, alignof(T));
    T *arr = static_cast<T *>(p);
    for (size_t i = 0; i < n; i++)
      new (&arr[i]) T();
    return arr;
  }

  // Allocate an arena array and copy-assign each element from `src`.
  // Unlike copy_array, this works for trivially-destructible types
  // that aren't trivially-copyable (e.g. AST nodes holding non-POD
  // members) by going through their assignment operator.
  template <class T> T *copy_vec(const std::vector<T> &src) {
    T *arr = make_array<T>(src.size());
    for (size_t i = 0; i < src.size(); i++)
      arr[i] = src[i];
    return arr;
  }

  // Copy a span of trivially-copyable T into the arena.
  template <class T> T *copy_array(const T *src, size_t n) {
    static_assert(std::is_trivially_copyable_v<T>);
    void *p = allocate(sizeof(T) * n, alignof(T));
    if (n)
      std::memcpy(p, src, sizeof(T) * n);
    return static_cast<T *>(p);
  }

  // Copy a string into the arena and return a NUL-terminated pointer.
  char *strdup(const char *s, size_t n) {
    char *p = static_cast<char *>(allocate(n + 1, 1));
    if (n)
      std::memcpy(p, s, n);
    p[n] = 0;
    return p;
  }

private:
  static constexpr size_t kBlockSize = 64 * 1024;
  std::vector<void *> blocks_;
  char *ptr_ = nullptr;
  char *end_ = nullptr;

  void grow(size_t min_size) {
    size_t sz = kBlockSize > min_size ? kBlockSize : min_size + 64;
    void *block = std::malloc(sz);
    if (!block)
      std::abort();
    blocks_.push_back(block);
    ptr_ = static_cast<char *>(block);
    end_ = ptr_ + sz;
  }
};

} // namespace sail

#endif
