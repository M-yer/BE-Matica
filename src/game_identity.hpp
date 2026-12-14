#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <sys/uio.h>
#include <unistd.h>
#include <unordered_map>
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

// Strips the first `bytes` tokens from a space-separated byte signature (used when another mod's inline hook
// overwrote a function's prologue). Empty if fewer tokens remain.
inline std::string signatureTail(std::string_view sig, size_t bytes = 16) {
  size_t pos = 0, skipped = 0;
  while (pos < sig.size() && skipped < bytes) {
    while (pos < sig.size() && sig[pos] == ' ') ++pos;
    if (pos >= sig.size()) break;
    while (pos < sig.size() && sig[pos] != ' ') ++pos;
    ++skipped;
  }
  while (pos < sig.size() && sig[pos] == ' ') ++pos;
  return skipped == bytes && pos < sig.size() ? std::string(sig.substr(pos)) : std::string();
}

struct SigTarget {
  const char *name;
  const char *sig;
  // nullptr = auto-strip first `tailOffset` bytes of `sig`; "" = disable tail fallback; non-empty = explicit tail sig.
  const char *tail = nullptr;
  uintptr_t tailOffset = 16;
};

// Resolves `targets` in one pass; for any miss whose prologue another mod may have hooked, retries once using its
// prologue-free tail and subtracts `tailOffset`. `resolve` maps a batch of signatures to addresses (0 = not found).
template <class ResolveFn>
inline std::unordered_map<std::string, uintptr_t> resolveWithPrologueFallback(
    const std::vector<SigTarget> &targets, ResolveFn &&resolve, std::vector<std::string> *fellBack = nullptr) {
  std::vector<std::string> primary;
  primary.reserve(targets.size());
  for (const auto &t : targets) primary.emplace_back(t.sig);
  auto found = resolve(primary);

  struct RetryEntry {
    const SigTarget *target;
    std::string tailSig;
  };
  std::vector<RetryEntry> retries;
  std::vector<std::string> tailSigs;
  for (const auto &t : targets) {
    if (const auto it = found.find(t.sig); it != found.end() && it->second) continue;
    if (t.tail && t.tail[0] == '\0') continue;
    std::string tail = t.tail ? std::string(t.tail) : signatureTail(t.sig, t.tailOffset);
    if (tail.empty()) continue;
    tailSigs.push_back(tail);
    retries.push_back({&t, std::move(tail)});
  }
  if (!tailSigs.empty()) {
    const auto tailFound = resolve(tailSigs);
    for (const auto &r : retries) {
      const auto it = tailFound.find(r.tailSig);
      if (it != tailFound.end() && it->second > r.target->tailOffset) {
        found[r.target->sig] = it->second - r.target->tailOffset;
        if (fellBack) fellBack->emplace_back(r.target->name);
      }
    }
  }
  return found;
}

// True for the 3-instruction `adrp x0, #page; add x0, x0, #imm; ret` leaf used by BlockRegistry right before BlockLookupByName.
inline bool looksLikeAdrpAddRet(const uint32_t insns[3]) {
  return (insns[0] & 0x9F00001Fu) == 0x90000000u && (insns[1] & 0xFFC003FFu) == 0x91000000u && insns[2] == 0xD65F03C0u;
}

// Extracts the 5 helpers (isBusy, Tessellator::end, Mesh::render(slot0), ~Mesh, Tessellator::clear) from the
// ARM64 machine code of slot-0 renderMeshImmediately by scanning its BL instructions up to the first `ret` and
// anchoring against the signature-verified `expectedTessEnd` and `expectedMeshDtor` targets (no hardcoded offsets).
struct RenderMeshTexHelpers {
  uintptr_t tessBusy = 0;
  uintptr_t tessEnd = 0;
  uintptr_t meshRender = 0;
  uintptr_t meshDtor = 0;
  uintptr_t tessClear = 0;
};
inline bool decodeRenderMeshTexBls(uintptr_t fnAddr, const uint32_t *insns, size_t count, uintptr_t expectedTessEnd,
                                   uintptr_t expectedMeshDtor, RenderMeshTexHelpers &out) {
  out = {};
  if (!fnAddr || !insns || !expectedTessEnd || !expectedMeshDtor) return false;
  struct Call {
    size_t index;
    uintptr_t target;
  };
  std::vector<Call> bls;
  for (size_t i = 0; i < count; ++i) {
    const uint32_t w = insns[i];
    if (w == 0xD65F03C0u) break;  // ret: stop before unwind/cleanup epilogue
    if ((w & 0xFC000000u) == 0x94000000u) {
      const int64_t imm = static_cast<int64_t>(static_cast<int32_t>(w << 6) >> 6) * 4;
      bls.push_back({i, static_cast<uintptr_t>(static_cast<int64_t>(fnAddr + i * 4) + imm)});
    }
  }
  for (size_t k = 2; k + 3 < bls.size(); ++k) {
    if (bls[k].target != expectedTessEnd || bls[k + 2].target != expectedMeshDtor) continue;
    // Verify the first BL is Tessellator::isBusy by checking it is immediately tested with `tbnz w0, #0, ...`.
    const size_t busyIdx = bls[0].index;
    if (busyIdx + 1 >= count || (insns[busyIdx + 1] & 0xFFF8001Fu) != 0x37000000u) continue;
    out = {bls[0].target, bls[k].target, bls[k + 1].target, bls[k + 2].target, bls[k + 3].target};
    return true;
  }
  return false;
}

// Decodes BlockSource::getChunk's vtable byte offset out of BlockSource::getBlock's ARM64 code: the
// `ldr x8, [x8, #slot]` right before its first `blr x8` (0x148 on 1.26.66.1, 0x150 on 1.26.70.3). 0 if not found.
inline unsigned decodeChunkSlot(const uint32_t *code, size_t count) {
  if (!code) return 0;
  for (size_t i = 1; i < count; ++i)
    if (code[i] == 0xD63F0100u && (code[i - 1] & 0xFFC003FFu) == 0xF9400108u) return ((code[i - 1] >> 10) & 0xFFFu) * 8;
  return 0;
}

}  // namespace bematica::game
