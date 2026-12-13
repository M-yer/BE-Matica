#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <sys/uio.h>
#include <unistd.h>
#include <vector>

namespace bematica::game {

inline bool readGameMemory(const void *address, void *out, size_t size) {
  iovec local{out, size};
  iovec remote{reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(address) & 0x00FFFFFFFFFFFFFFULL), size};
  return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(size);
}

struct VirtualIdentity {
  unsigned slot;
  void *function = nullptr;

  bool matches(const void *object) const {
    const char *table = nullptr;
    void *entry = nullptr;
    return function && object && readGameMemory(object, &table, sizeof(table)) && table &&
           readGameMemory(table + slot, &entry, sizeof(entry)) && entry == function;
  }

  void *field(const void *owner, int offset) const {
    void *object = nullptr;
    if (!owner || offset < 0 || !readGameMemory(static_cast<const char *>(owner) + offset, &object, sizeof(object))) return nullptr;
    return matches(object) ? object : nullptr;
  }

  int find(const void *owner, unsigned from, unsigned to) const {
    if (!owner || !function) return -1;
    // Read the owner's fields in one go (a system call each was most of the cost); numbers and nulls need no look.
    std::vector<uintptr_t> fields((to - from) / sizeof(void *));
    const bool whole = readGameMemory(static_cast<const char *>(owner) + from, fields.data(), fields.size() * sizeof(void *));
    for (unsigned offset = from; offset < to; offset += sizeof(void *)) {
      if (whole && !plausiblePointer(fields[(offset - from) / sizeof(void *)])) continue;
      if (field(owner, offset)) return static_cast<int>(offset);
    }
    return -1;
  }

  static bool plausiblePointer(uintptr_t value) {
    value &= 0x00FFFFFFFFFFFFFFULL;  // Android tags heap pointers in the top byte
    return value >= 0x10000 && value < (1ULL << 48) && value % alignof(void *) == 0;
  }
};

// Spaces out a lookup that keeps failing. Searching game objects takes thousands of system calls, and on the render
// thread one per frame drops the game below 10 FPS.
class Retry {
public:
  Retry(int64_t firstMs, int64_t maxMs) : first_(firstMs), max_(maxMs), wait_(firstMs) {}
  bool due(int64_t nowMs) const { return nowMs >= next_; }
  void failed(int64_t nowMs) {
    next_ = nowMs + wait_;
    wait_ = std::min(wait_ * 2, max_);
  }
  void succeeded() { next_ = 0, wait_ = first_; }

private:
  int64_t first_, max_, wait_, next_ = 0;
};

inline int64_t steadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace bematica::game
