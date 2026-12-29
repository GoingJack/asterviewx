#pragma once

#include <memory>
#include <vector>

#ifdef __APPLE__
#include <sys/mman.h>
#include <limits>
#include <new>
#endif

namespace FileSearch {
#ifdef __APPLE__
// macOS can keep hundreds of MiB in malloc's free lists after a full scan.
// Unmap the large index buffers on release without purging memory belonging
// to the player, the decoder or other features. Small vectors use malloc.
template <class T>
struct PageAllocator {
  using value_type = T;
  static constexpr size_t threshold = 128 * 1024;

  PageAllocator() = default;
  template <class U>
  PageAllocator(const PageAllocator<U>&) noexcept {}

  T* allocate(size_t n) {
    if (n > std::numeric_limits<size_t>::max() / sizeof(T)) throw std::bad_array_new_length();
    const auto bytes = n * sizeof(T);
    if (bytes < threshold) return std::allocator<T>{}.allocate(n);
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED) throw std::bad_alloc();
    return static_cast<T*>(p);
  }

  void deallocate(T* p, size_t n) noexcept {
    const auto bytes = n * sizeof(T);
    if (bytes < threshold) std::allocator<T>{}.deallocate(p, n);
    else munmap(p, bytes);
  }

  template <class U>
  bool operator==(const PageAllocator<U>&) const noexcept { return true; }
  template <class U>
  bool operator!=(const PageAllocator<U>&) const noexcept { return false; }
};

template <class T>
using IndexBuffer = std::vector<T, PageAllocator<T>>;
#else
template <class T>
using IndexBuffer = std::vector<T>;
#endif
}  // namespace FileSearch
