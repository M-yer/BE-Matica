#pragma once

#include <cstddef>
#include <cstdint>
#include <sys/uio.h>
#include <unistd.h>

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
    if (owner && function)
      for (unsigned offset = from; offset < to; offset += sizeof(void *))
        if (field(owner, offset)) return static_cast<int>(offset);
    return -1;
  }
};

}  // namespace bematica::game
