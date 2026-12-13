#include "game_identity.hpp"
#include <cassert>
#include <cstdio>

using namespace bematica::game;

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
  std::printf("identity_test: ok (%d tries in a minute)\n", tries);
}
