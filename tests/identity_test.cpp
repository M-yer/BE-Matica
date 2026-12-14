#include "game_identity.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace bematica::game;

namespace {
// Toy signature scanner over an in-memory byte buffer (mirrors pl::memory::resolveSignatures for host tests).
std::unordered_map<std::string, uintptr_t> scanBuffer(const std::vector<uint8_t> &buf,
                                                      const std::vector<std::string> &sigs) {
  std::unordered_map<std::string, uintptr_t> out;
  const auto base = reinterpret_cast<uintptr_t>(buf.data());
  for (const std::string &sig : sigs) {
    std::vector<int> pat;
    for (size_t i = 0; i < sig.size();) {
      while (i < sig.size() && sig[i] == ' ') ++i;
      if (i >= sig.size()) break;
      if (sig[i] == '?') {
        pat.push_back(-1);
        while (i < sig.size() && sig[i] != ' ') ++i;
      } else {
        pat.push_back(static_cast<int>(std::strtoul(sig.c_str() + i, nullptr, 16)));
        while (i < sig.size() && sig[i] != ' ') ++i;
      }
    }
    uintptr_t hit = 0;
    for (size_t pos = 0; !pat.empty() && pos + pat.size() <= buf.size(); ++pos) {
      bool ok = true;
      for (size_t k = 0; k < pat.size(); ++k)
        if (pat[k] >= 0 && buf[pos + k] != static_cast<uint8_t>(pat[k])) {
          ok = false;
          break;
        }
      if (ok) {
        hit = base + pos;
        break;
      }
    }
    out[sig] = hit;
  }
  return out;
}

void testPrologueFallback() {
  assert(signatureTail("01 02 03 04 05 06", 4) == "05 06");
  assert(signatureTail("01 02 03 04", 4).empty());

  // Fake lib buffer with two functions: one whose game.hpp sig has a unique +16 tail, one needing an explicit +16 tail.
  std::vector<uint8_t> mem(256, 0xCC);
  const uint8_t fnA[24] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B,
                           0x1C, 0x1D, 0x1E, 0x1F, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xF1, 0xF2, 0xF3};
  const uint8_t fnB[28] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D,
                           0x2E, 0x2F, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C};
  std::memcpy(mem.data() + 32, fnA, sizeof(fnA));
  std::memcpy(mem.data() + 128, fnB, sizeof(fnB));
  const auto base = reinterpret_cast<uintptr_t>(mem.data());

  const std::vector<SigTarget> targets = {
      {"FnA", "10 11 12 13 14 15 16 17 18 19 1A 1B 1C 1D 1E 1F AA BB CC DD EE F1 F2 F3"},
      {"FnB", "20 21 22 23 24 25 26 27 28 29 2A 2B 2C 2D 2E 2F 31 32 33 34",
       "31 32 33 34 35 36 37 38 39 3A 3B 3C", 16},
      {"Disabled", "99 98 97 96 95 94 93 92 91 90 89 88 87 86 85 84 83 82", "", 0},
  };

  // Unhooked: resolves in a single pass with zero fallbacks.
  int calls = 0;
  auto resolve = [&](const std::vector<std::string> &sigs) {
    ++calls;
    return scanBuffer(mem, sigs);
  };
  std::vector<std::string> fellBack;
  auto found = resolveWithPrologueFallback(targets, resolve, &fellBack);
  assert(calls == 1 && fellBack.empty());
  assert(found[targets[0].sig] == base + 32 && found[targets[1].sig] == base + 128 && found[targets[2].sig] == 0);

  // Simulate another mod overwriting the first 16 bytes (ARM64 inline detour) of both FnA and FnB.
  std::memset(mem.data() + 32, 0x58, 16);
  std::memset(mem.data() + 128, 0x58, 16);
  calls = 0;
  fellBack.clear();
  found = resolveWithPrologueFallback(targets, resolve, &fellBack);
  assert(calls == 2 && fellBack.size() == 2);
  assert(found[targets[0].sig] == base + 32 && found[targets[1].sig] == base + 128 && found[targets[2].sig] == 0);

  // BlockRegistry leaf check (adrp x0; add x0, x0, #imm; ret).
  const uint32_t regLeaf[3] = {0xB001E880u, 0x9109A000u, 0xD65F03C0u};
  const uint32_t badLeaf[3] = {0xB001E880u, 0x9109A000u, 0xD503201Fu};
  assert(looksLikeAdrpAddRet(regLeaf) && !looksLikeAdrpAddRet(badLeaf));

  // Structural BL extractor for slot-0 renderMeshImmediately (actual 1.26.70.3 BL layout + shifted layout).
  auto encodeBl = [](uintptr_t pc, uintptr_t dst) -> uint32_t {
    const int64_t diff = (static_cast<int64_t>(dst) - static_cast<int64_t>(pc)) / 4;
    return 0x94000000u | (static_cast<uint32_t>(diff) & 0x03FFFFFFu);
  };
  const uintptr_t fn = 0x0ad0c18c;
  const uintptr_t busy = 0x0a1c81f8, helper = 0x0ad0bd8c, tessEnd = 0x0a1ca29c;
  const uintptr_t meshRender = 0x117219d8, meshDtor = 0x11720548, tessClear = 0x0a1c7c98;
  uint32_t code[64];
  for (auto &w : code) w = 0xD503201Fu;  // NOP
  code[16] = encodeBl(fn + 16 * 4, busy);
  code[17] = 0x370002E0u;  // tbnz w0, #0, ...
  code[18] = encodeBl(fn + 18 * 4, helper);
  code[26] = encodeBl(fn + 26 * 4, tessEnd);
  code[35] = encodeBl(fn + 35 * 4, meshRender);
  code[37] = encodeBl(fn + 37 * 4, meshDtor);
  code[39] = encodeBl(fn + 39 * 4, tessClear);
  code[50] = 0xD65F03C0u;  // ret
  RenderMeshTexHelpers h{};
  assert(decodeRenderMeshTexBls(fn, code, std::size(code), tessEnd, meshDtor, h));
  assert(h.tessBusy == busy && h.tessEnd == tessEnd && h.meshRender == meshRender && h.meshDtor == meshDtor &&
         h.tessClear == tessClear);
  // Rejects mismatched TessellatorEnd or missing tbnz guard.
  assert(!decodeRenderMeshTexBls(fn, code, std::size(code), tessEnd + 4, meshDtor, h));
  code[17] = 0xD503201Fu;
  assert(!decodeRenderMeshTexBls(fn, code, std::size(code), tessEnd, meshDtor, h));

  // BlockSource::getBlock getChunk vtable slot decoding (1.26.70.3 = 0x150, 1.26.66.1 = 0x148), even if prologue is hooked.
  uint32_t getBlockCode[32];
  for (auto &w : getBlockCode) w = 0xD503201Fu;
  getBlockCode[0] = 0x58000050u;  // simulated hook jump in first 16 bytes
  getBlockCode[1] = 0xD61F0200u;
  getBlockCode[22] = 0xF940A908u;  // ldr x8, [x8, #0x150]
  getBlockCode[23] = 0xD63F0100u;  // blr x8
  assert(decodeChunkSlot(getBlockCode, std::size(getBlockCode)) == 0x150);
  getBlockCode[22] = 0xF940A508u;  // ldr x8, [x8, #0x148]
  assert(decodeChunkSlot(getBlockCode, std::size(getBlockCode)) == 0x148);
  getBlockCode[23] = 0xD503201Fu;
  assert(decodeChunkSlot(getBlockCode, std::size(getBlockCode)) == 0);
}
}  // namespace

int main() {
  // An owner with the wanted object at one field, among nulls, numbers, unmapped addresses and other objects.
  int target = 0, other = 0;
  void *table[4] = {nullptr, nullptr, &target, nullptr}, *otherTable[4] = {&other, &other, &other, &other};
  struct Object { void *vtable; } wanted{table}, decoy{otherTable};
  uintptr_t owner[0x1000 / 8] = {};
  for (size_t i = 0; i < std::size(owner); ++i)
    owner[i] = i % 4 == 0 ? 0 : i % 4 == 1 ? i * 8 : i % 4 == 2 ? 0x7000000000ULL + i * 8 : reinterpret_cast<uintptr_t>(&decoy);
  const VirtualIdentity id{16, &target};
  assert(id.find(owner, 0, 0x1000) == -1);
  owner[300] = reinterpret_cast<uintptr_t>(&wanted) | (0xB4ULL << 56);  // tagged, as on Android
  assert(id.find(owner, 0, 0x1000) == 2400 && id.field(owner, 2400));
  assert((VirtualIdentity{16, nullptr}.find(owner, 0, 0x1000) == -1));  // signature missing on this version
  assert(id.find(nullptr, 0, 0x1000) == -1 && id.find(reinterpret_cast<void *>(0x7000000000ULL), 0, 0x1000) == -1);

  // A lookup that always fails for a minute of 60 FPS frames: a handful of tries instead of 3600.
  Retry retry(1000, 30000);
  int tries = 0;
  for (int64_t now = 1; now < 60'000; now += 16)
    if (retry.due(now)) ++tries, retry.failed(now);
  assert(tries >= 3 && tries <= 7);
  retry.succeeded();
  assert(retry.due(60'000));
  testPrologueFallback();
  std::printf("identity_test: ok (%d tries in a minute)\n", tries);
}
