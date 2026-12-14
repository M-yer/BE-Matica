// Host-side tests for Easy Place pure state machines (post-paste progress recheck, remote-server gating).
#include "easyplace.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <unordered_set>
#include <vector>

using namespace bematica;
using bematica::easyplace::detail::PasteRecheck;

namespace {
int failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                 \
    }                                                             \
  } while (0)
}  // namespace

int main() {
  const int dummyStructA = 1, dummyStructB = 2;
  const std::array<int, 3> origin{10, 64, -20};
  const View view{.rotation = 1, .mirror = false, .layers = View::Layers::All, .layer = 0};

  // 1. Delayed post-sync recheck: no premature checkPlaced during paste or before sync delay.
  {
    PasteRecheck r;
    r.start(&dummyStructA, origin, view);
    for (int i = 0; i < 5; ++i) r.record(packWorld(10 + i, 64, -20));

    std::unordered_set<uint64_t> placed;
    std::vector<std::array<int, 3>> checked;
    auto getPlaced = [&] { return placed; };
    auto onCheck = [&](int x, int y, int z) { checked.push_back({x, y, z}); };

    // Still pasting: must emit nothing.
    CHECK(r.tick(1000, true, getPlaced, onCheck) == 0);
    CHECK(checked.empty());

    // Paste finishes at t=1000; before t=1350 must emit nothing (waiting for client chunk sync).
    r.finishPaste(1000);
    CHECK(r.active() && r.pass() == 1);
    CHECK(r.tick(1200, true, getPlaced, onCheck) == 0);
    CHECK(checked.empty());

    // At t=1350, client already synced 2 of the 5 blocks; only the 3 missing ones get checkPlaced.
    placed.insert(packWorld(10, 64, -20));
    placed.insert(packWorld(12, 64, -20));
    CHECK(r.tick(1350, true, getPlaced, onCheck) == 3);
    CHECK(checked.size() == 3);
    // Moved to pass 2 for the 3 cells that were not yet in placed.
    CHECK(r.active() && r.pass() == 2);
    CHECK(r.pendingCount() == 3);

    // Before pass 2 time (t=2200), nothing emitted.
    CHECK(r.tick(2000, true, getPlaced, onCheck) == 0);
    CHECK(checked.size() == 3);

    // Client now synced 2 more cells; pass 2 at t=2200 only rechecks the 1 still-missing cell, then finishes.
    placed.insert(packWorld(11, 64, -20));
    placed.insert(packWorld(13, 64, -20));
    CHECK(r.tick(2200, true, getPlaced, onCheck) == 1);
    CHECK(checked.size() == 4);
    CHECK(checked.back() == (std::array<int, 3>{14, 64, -20}));
    CHECK(!r.active());
  }

  // 2. If scanner already picked up 100% of pasted cells before pass 1, zero checkPlaced calls and immediate finish.
  {
    PasteRecheck r;
    r.start(&dummyStructA, origin, view);
    std::unordered_set<uint64_t> placed;
    for (int i = 0; i < 4; ++i) {
      const uint64_t k = packWorld(-5 + i, -60, 100);
      r.record(k);
      placed.insert(k);
    }
    r.finishPaste(500);
    size_t calls = 0;
    CHECK(r.tick(900, true, [&] { return placed; }, [&](int, int, int) { ++calls; }) == 0);
    CHECK(calls == 0);
    CHECK(!r.active());
  }

  // 3. Bounded batching: maxBatch caps checks per tick so large pastes never stall the render thread.
  {
    PasteRecheck r;
    r.start(&dummyStructA, origin, view);
    for (int i = 0; i < 10; ++i) r.record(packWorld(i, 70, 0));
    r.finishPaste(0);
    std::unordered_set<uint64_t> placed;
    size_t calls = 0;
    CHECK(r.tick(400, true, [&] { return placed; }, [&](int, int, int) { ++calls; }, 4) == 4);
    CHECK(r.active() && r.pass() == 1);
    CHECK(r.tick(450, true, [&] { return placed; }, [&](int, int, int) { ++calls; }, 4) == 4);
    CHECK(r.active() && r.pass() == 1);
    CHECK(r.tick(500, true, [&] { return placed; }, [&](int, int, int) { ++calls; }, 4) == 2);
    CHECK(r.active() && r.pass() == 2);
    CHECK(calls == 10);
  }

  // 4. Cancels cleanly if user moves/rotates/unloads the hologram before recheck completes.
  {
    PasteRecheck r;
    r.start(&dummyStructA, origin, view);
    r.record(packWorld(10, 64, -20));
    r.finishPaste(0);
    CHECK(r.sameTarget(&dummyStructA, origin, view));
    CHECK(!r.sameTarget(&dummyStructB, origin, view));
    CHECK(!r.sameTarget(&dummyStructA, {11, 64, -20}, view));
    View rotated = view;
    rotated.rotation = 2;
    CHECK(!r.sameTarget(&dummyStructA, origin, rotated));
    size_t calls = 0;
    CHECK(r.tick(500, false, [] { return std::unordered_set<uint64_t>{}; }, [&](int, int, int) { ++calls; }) == 0);
    CHECK(calls == 0);
    CHECK(!r.active());
  }

  // 5. Server/Realms capability gating: remote servers disable server-thread-only helpers so no jobs get stuck,
  //    while keeping legit client-side paths and respecting the printer opt-in rule.
  {
    const auto local = bematica::easyplace::detail::capabilities(true, true, false, true);
    CHECK(local.serverOrient && local.serverFacing && local.serverInventoryMove && local.serverCreativeInject);
    CHECK(local.serverAutoSneak && local.serverPaste);
    CHECK(local.clientHotbarSelect && local.clientPickBlock && local.printer);

    const auto localNoHook = bematica::easyplace::detail::capabilities(true, false, false, false);
    CHECK(!localNoHook.serverAutoSneak && !localNoHook.printer);

    const auto remoteDefault = bematica::easyplace::detail::capabilities(false, true, false, true);
    CHECK(!remoteDefault.serverOrient && !remoteDefault.serverFacing);
    CHECK(!remoteDefault.serverInventoryMove && !remoteDefault.serverCreativeInject);
    CHECK(!remoteDefault.serverAutoSneak && !remoteDefault.serverPaste);
    CHECK(remoteDefault.clientHotbarSelect && remoteDefault.clientPickBlock);
    CHECK(!remoteDefault.printer);  // printer stays off on remote servers without explicit opt-in

    const auto remoteOptIn = bematica::easyplace::detail::capabilities(false, true, true, true);
    CHECK(!remoteOptIn.serverOrient && !remoteOptIn.serverCreativeInject && !remoteOptIn.serverPaste);
    CHECK(remoteOptIn.printer && remoteOptIn.clientHotbarSelect && remoteOptIn.clientPickBlock);
  }

  if (failures) {
    std::printf("%d failure(s)\n", failures);
    return EXIT_FAILURE;
  }
  std::puts("easyplace_test OK");
  return EXIT_SUCCESS;
}
