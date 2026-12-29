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
    View sliced = view;
    sliced.sliceBy = View::SliceBy::X;
    CHECK(!r.sameTarget(&dummyStructA, origin, sliced));
    View byMat = view;
    byMat.layers = View::Layers::From;
    byMat.sliceBy = View::SliceBy::Material;
    byMat.layerMaterial = "stone";
    CHECK(!r.sameTarget(&dummyStructA, origin, byMat));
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

    // Restock capability gating: clientRestock works on both local and remote servers; shulker refill is own-world only.
    const auto localRestock = bematica::easyplace::detail::capabilities(true, false, false, true, true, true, true);
    CHECK(localRestock.clientRestock && localRestock.serverShulkerRefill);

    const auto localShulkerOff = bematica::easyplace::detail::capabilities(true, false, false, true, true, false, true);
    CHECK(localShulkerOff.clientRestock && !localShulkerOff.serverShulkerRefill);

    const auto localNoSigs = bematica::easyplace::detail::capabilities(true, false, false, true, false, true, false);
    CHECK(!localNoSigs.clientRestock && !localNoSigs.serverShulkerRefill);

    const auto remoteRestock = bematica::easyplace::detail::capabilities(false, false, false, true, true, true, true);
    CHECK(remoteRestock.clientRestock);
    CHECK(!remoteRestock.serverShulkerRefill);  // never touch shulkers on remote servers
    CHECK(!remoteRestock.serverInventoryMove);
  }

  // 6. Hotbar slot selection for restock: never overwrite an occupied slot (especially the held item) in survival.
  {
    using bematica::easyplace::detail::pickRestockSlot;
    std::array<bool, 9> allEmpty{};
    CHECK(pickRestockSlot(allEmpty, 4, true) == 4);  // prefers empty selected slot
    CHECK(pickRestockSlot(allEmpty, 0, true) == 0);

    std::array<bool, 9> someOccupied{true, true, false, true, true, true, false, true, true};
    CHECK(pickRestockSlot(someOccupied, 0, true) == 2);  // falls back to first empty hotbar slot
    CHECK(pickRestockSlot(someOccupied, 6, true) == 6);  // selected slot is empty -> keeps it

    std::array<bool, 9> allFull{true, true, true, true, true, true, true, true, true};
    for (int sel = 0; sel < 9; ++sel) {
      CHECK(pickRestockSlot(allFull, sel, true) == -1);    // survival: NEVER overwrite held item
      CHECK(pickRestockSlot(allFull, sel, false) == sel);  // creative may replace selected
    }
    CHECK(pickRestockSlot(allFull, -1, false) == -1);
    CHECK(pickRestockSlot(allFull, 9, false) == -1);
    CHECK(pickRestockSlot(someOccupied, -1, true) == 2);
  }

  // 7. Shulker box name matching, net-id validation, largest-stack selection, and in-flight deduplication.
  {
    using namespace bematica::easyplace::detail;
    CHECK(isShulkerBoxName("minecraft:shulker_box"));
    CHECK(isShulkerBoxName("minecraft:undyed_shulker_box"));
    CHECK(isShulkerBoxName("minecraft:light_blue_shulker_box"));
    CHECK(isShulkerBoxName("red_shulker_box"));
    CHECK(!isShulkerBoxName("minecraft:chest"));
    CHECK(!isShulkerBoxName("minecraft:shulker_shell"));
    CHECK(!isShulkerBoxName("_shulker_box"));
    CHECK(!isShulkerBoxName(""));

    CHECK(isValidSourceNetId(0, 1));
    CHECK(isValidSourceNetId(0, 42));
    CHECK(!isValidSourceNetId(0, 0));
    CHECK(!isValidSourceNetId(0, -1));
    CHECK(isValidSourceNetId(1, -3));
    CHECK(isValidSourceNetId(2, -1));
    CHECK(!isValidSourceNetId(-1, 5));
    CHECK(!isValidSourceNetId(3, 5));

    CHECK(pickBestStackIndex({}) == -1);
    CHECK(pickBestStackIndex({0, 0, -1}) == -1);
    CHECK(pickBestStackIndex({16, 64, 32, 64}) == 1);  // largest, ties broken by lowest index
    CHECK(pickBestStackIndex({0, 5, 12, 12}) == 2);

    RestockTracker tr;
    CHECK(!tr.inFlight(1000, 0xABC, 3));
    tr.record(1000, 0xABC, 15, 3, 500);
    CHECK(tr.inFlight(1200, 0xABC, 3));
    CHECK(!tr.inFlight(1200, 0xDEF, 3));  // different item
    CHECK(!tr.inFlight(1200, 0xABC, 4));  // different dest slot
    CHECK(!tr.inFlight(1500, 0xABC, 3));  // cooldown elapsed
    CHECK(tr.lastSource() == 15 && tr.lastDest() == 3);
    tr.clear();
    CHECK(!tr.inFlight(1100, 0xABC, 3));
  }

  // 8. Shulker box refill conservation tests: zero item loss, zero duplication, metadata preserved.
  {
    using namespace bematica::easyplace::detail;

    auto makeItem = [](const std::string &name, int count, int slot) {
      nbt::Tag entry;
      entry.type = nbt::Type::Compound;
      entry.keys = {"Name", "Count", "Slot"};
      nbt::Tag n;
      n.type = nbt::Type::String;
      n.s = name;
      nbt::Tag c;
      c.type = nbt::Type::Byte;
      c.i = count;
      nbt::Tag s;
      s.type = nbt::Type::Byte;
      s.i = slot;
      entry.items = {std::move(n), std::move(c), std::move(s)};
      return entry;
    };

    auto makeShulker = [](std::vector<nbt::Tag> entries, const std::string &customName = "Stone Box") {
      nbt::Tag root;
      root.type = nbt::Type::Compound;
      nbt::Tag items;
      items.type = nbt::Type::List;
      items.listType = nbt::Type::Compound;
      items.items = std::move(entries);
      nbt::Tag display;
      display.type = nbt::Type::Compound;
      nbt::Tag dn;
      dn.type = nbt::Type::String;
      dn.s = customName;
      display.keys = {"Name"};
      display.items = {std::move(dn)};
      root.keys = {"display", "Items"};
      root.items = {std::move(display), std::move(items)};
      return root;
    };

    auto matchesName = [](const std::string &target) {
      return [target](const nbt::Tag &entry) {
        const nbt::Tag *name = findCompoundField(entry, "Name");
        return name && name->type == nbt::Type::String && name->s == target;
      };
    };

    // 8a. Picks largest matching stack, erases emptied entry, preserves other items & custom name.
    {
      nbt::Tag shulker = makeShulker({
          makeItem("minecraft:cobblestone", 16, 0),
          makeItem("minecraft:oak_planks", 12, 1),
          makeItem("minecraft:cobblestone", 64, 2),
          makeItem("minecraft:cobblestone", 32, 5),
      });
      const int cobbleBefore = countMatchingInShulkerNbt(shulker, matchesName("minecraft:cobblestone"));
      const int planksBefore = countMatchingInShulkerNbt(shulker, matchesName("minecraft:oak_planks"));
      CHECK(cobbleBefore == 112 && planksBefore == 12);

      nbt::Tag extracted;
      int taken = 0;
      CHECK(extractFromShulkerNbt(shulker, matchesName("minecraft:cobblestone"), 64, extracted, taken));
      CHECK(taken == 64);
      const nbt::Tag *extCount = findCompoundField(extracted, "Count");
      CHECK(extCount && extCount->i == 64);

      const int cobbleAfter = countMatchingInShulkerNbt(shulker, matchesName("minecraft:cobblestone"));
      const int planksAfter = countMatchingInShulkerNbt(shulker, matchesName("minecraft:oak_planks"));
      CHECK(cobbleAfter + taken == cobbleBefore);  // exact conservation
      CHECK(planksAfter == planksBefore);          // unrelated items untouched

      const nbt::Tag *itemsList = findCompoundField(shulker, "Items");
      CHECK(itemsList && itemsList->items.size() == 3);  // emptied stack removed, not left at Count=0
      const nbt::Tag *disp = findCompoundField(shulker, "display");
      const nbt::Tag *dn = disp ? findCompoundField(*disp, "Name") : nullptr;
      CHECK(dn && dn->s == "Stone Box");
    }

    // 8b. Partial take decrements Count in place without losing or duplicating items.
    {
      nbt::Tag shulker = makeShulker({makeItem("minecraft:stone", 64, 0)});
      nbt::Tag extracted;
      int taken = 0;
      CHECK(extractFromShulkerNbt(shulker, matchesName("minecraft:stone"), 20, extracted, taken));
      CHECK(taken == 20);
      CHECK(countMatchingInShulkerNbt(shulker, matchesName("minecraft:stone")) == 44);
      const nbt::Tag *extCount = findCompoundField(extracted, "Count");
      CHECK(extCount && extCount->i == 20);
      const nbt::Tag *itemsList = findCompoundField(shulker, "Items");
      CHECK(itemsList && itemsList->items.size() == 1);
    }

    // 8c. Exhaustive drain across multiple stacks: invariant holds on every single step until empty.
    {
      nbt::Tag shulker = makeShulker({
          makeItem("minecraft:stone", 1, 0),
          makeItem("minecraft:glass", 25, 1),
          makeItem("minecraft:stone", 17, 2),
          makeItem("minecraft:stone", 64, 3),
          makeItem("minecraft:glass", 15, 4),
          makeItem("minecraft:stone", 64, 5),
          makeItem("minecraft:stone", 9, 6),
      });
      const int initialStone = countMatchingInShulkerNbt(shulker, matchesName("minecraft:stone"));
      const int initialGlass = countMatchingInShulkerNbt(shulker, matchesName("minecraft:glass"));
      CHECK(initialStone == 155 && initialGlass == 40);

      int totalTaken = 0;
      int steps = 0;
      while (true) {
        const int before = countMatchingInShulkerNbt(shulker, matchesName("minecraft:stone"));
        nbt::Tag extracted;
        int taken = 0;
        if (!extractFromShulkerNbt(shulker, matchesName("minecraft:stone"), 64, extracted, taken)) break;
        ++steps;
        const int after = countMatchingInShulkerNbt(shulker, matchesName("minecraft:stone"));
        const nbt::Tag *extCount = findCompoundField(extracted, "Count");
        CHECK(taken > 0 && taken <= 64);
        CHECK(extCount && extCount->i == taken);
        CHECK(after + taken == before);  // zero loss, zero duplication on every step
        totalTaken += taken;

        // Verify no zero-count ghost entries remain in the shulker.
        const nbt::Tag *itemsList = findCompoundField(shulker, "Items");
        CHECK(itemsList != nullptr);
        for (const auto &e : itemsList->items) {
          const nbt::Tag *c = findCompoundField(e, "Count");
          CHECK(c && c->i > 0);
        }
      }
      CHECK(steps == 5);
      CHECK(totalTaken == initialStone);
      CHECK(countMatchingInShulkerNbt(shulker, matchesName("minecraft:stone")) == 0);
      CHECK(countMatchingInShulkerNbt(shulker, matchesName("minecraft:glass")) == initialGlass);
    }

    // 8d. Non-matching / empty / malformed shulker NBT changes nothing.
    {
      nbt::Tag shulker = makeShulker({makeItem("minecraft:dirt", 32, 0)});
      nbt::Tag extracted;
      int taken = 0;
      CHECK(!extractFromShulkerNbt(shulker, matchesName("minecraft:stone"), 64, extracted, taken));
      CHECK(taken == 0);
      CHECK(countMatchingInShulkerNbt(shulker, matchesName("minecraft:dirt")) == 32);

      nbt::Tag emptyTag;
      CHECK(!extractFromShulkerNbt(emptyTag, matchesName("minecraft:stone"), 64, extracted, taken));
      CHECK(countMatchingInShulkerNbt(emptyTag, matchesName("minecraft:stone")) == 0);
    }

    // 8e. Transactional refill simulation: survival full-hotbar refusal & failed target write rollback.
    {
      struct Slot {
        std::string name;
        int count = 0;
        nbt::Tag userData;
      };
      std::array<Slot, 36> inv{};
      for (int i = 0; i < 9; ++i) inv[i] = {"minecraft:diamond_pickaxe", 1, {}};
      inv[12] = {"minecraft:purple_shulker_box", 1, makeShulker({makeItem("minecraft:stone", 40, 0)})};

      auto totalStone = [&] {
        int sum = 0;
        for (const auto &s : inv) {
          if (s.name == "minecraft:stone") sum += s.count;
          if (isShulkerBoxName(s.name)) sum += countMatchingInShulkerNbt(s.userData, matchesName("minecraft:stone"));
        }
        return sum;
      };

      auto runTransactionalRefill = [&](int selected, bool failTargetWrite) {
        std::array<bool, 9> occ{};
        for (int i = 0; i < 9; ++i) occ[i] = inv[i].count > 0;
        const int target = pickRestockSlot(occ, selected, true);  // survival
        if (target < 0) return false;
        nbt::Tag copy = inv[12].userData;
        nbt::Tag extracted;
        int taken = 0;
        if (!extractFromShulkerNbt(copy, matchesName("minecraft:stone"), 64, extracted, taken)) return false;
        if (failTargetWrite) return false;  // target failed -> original shulker untouched!
        inv[target] = {"minecraft:stone", taken, {}};
        if (inv[target].name == "minecraft:stone" && inv[target].count == taken) {
          inv[12].userData = std::move(copy);
          return true;
        }
        return false;
      };

      // Full hotbar in survival: refused, held pickaxe untouched, 40 stone conserved.
      CHECK(!runTransactionalRefill(0, false));
      CHECK(inv[0].name == "minecraft:diamond_pickaxe" && inv[0].count == 1);
      CHECK(totalStone() == 40);

      // Free hotbar slot 3, simulate failed target write: rolled back cleanly, 40 stone conserved.
      inv[3] = {};
      CHECK(!runTransactionalRefill(0, true));
      CHECK(inv[3].count == 0);
      CHECK(totalStone() == 40);

      // Normal commit into empty slot 3: succeeds, 40 stone moved with zero loss/dup, held slot 0 untouched.
      CHECK(runTransactionalRefill(0, false));
      CHECK(inv[0].name == "minecraft:diamond_pickaxe" && inv[0].count == 1);
      CHECK(inv[3].name == "minecraft:stone" && inv[3].count == 40);
      CHECK(countMatchingInShulkerNbt(inv[12].userData, matchesName("minecraft:stone")) == 0);
      CHECK(totalStone() == 40);
    }
  }

  // 6. Hands-free Printer policy: own worlds allow larger radius; servers enforce opt-in, normal reach & speed.
  {
    using bematica::easyplace::detail::PrinterConfig;
    using bematica::easyplace::detail::printerPolicy;

    // Defaults match existing behaviour: printer off, hands-free off, server opt-in off, skip liquids on.
    const PrinterConfig def{};
    CHECK(!def.enabled && !def.onServers && !def.handsFree && def.skipLiquids);
    CHECK(def.radius == PrinterConfig::kDefaultRadius);
    const auto defLocal = printerPolicy(def, true, true);
    CHECK(!defLocal.active && !defLocal.handsFreeActive && defLocal.skipLiquids);

    // Own world: larger radius up to kLocalMaxRadius allowed, clamped to [kMinRadius, kLocalMaxRadius].
    PrinterConfig cfg = def;
    cfg.enabled = true;
    cfg.handsFree = true;
    cfg.radius = 9;
    cfg.skipLiquids = false;
    const auto localBig = printerPolicy(cfg, true, true);
    CHECK(localBig.active && localBig.handsFreeActive);
    CHECK(localBig.reach == 9.0f);
    CHECK(localBig.minIntervalMs == PrinterConfig::kLocalPlaceIntervalMs);
    CHECK(!localBig.skipLiquids);

    cfg.radius = 99;
    CHECK(printerPolicy(cfg, true, true).reach == static_cast<float>(PrinterConfig::kLocalMaxRadius));
    cfg.radius = 0;
    CHECK(printerPolicy(cfg, true, true).reach == static_cast<float>(PrinterConfig::kMinRadius));

    // Missing tick hook disables hands-free cleanly while keeping button-held Printer active.
    cfg.radius = 6;
    const auto localNoTick = printerPolicy(cfg, true, false);
    CHECK(localNoTick.active && !localNoTick.handsFreeActive);

    // Remote server without opt-in: both Printer and hands-free stay off.
    cfg.onServers = false;
    cfg.radius = 10;
    const auto srvBlocked = printerPolicy(cfg, false, true);
    CHECK(!srvBlocked.active && !srvBlocked.handsFreeActive);
    CHECK(srvBlocked.reach == PrinterConfig::kServerMaxRadius);
    CHECK(srvBlocked.minIntervalMs == PrinterConfig::kServerPlaceIntervalMs);

    // Remote server with opt-in: active, but radius never exceeds normal reach and speed is normal placement speed.
    cfg.onServers = true;
    const auto srvAllowed = printerPolicy(cfg, false, true);
    CHECK(srvAllowed.active && srvAllowed.handsFreeActive);
    CHECK(srvAllowed.reach == PrinterConfig::kServerMaxRadius);
    CHECK(srvAllowed.minIntervalMs == PrinterConfig::kServerPlaceIntervalMs);

    // Remote server with smaller radius respects user's smaller value.
    cfg.radius = 3;
    CHECK(printerPolicy(cfg, false, true).reach == 3.0f);

    // Turning Printer off also disables hands-free even if handsFree toggle is on.
    cfg.enabled = false;
    const auto offWithHf = printerPolicy(cfg, true, true);
    CHECK(!offWithHf.active && !offWithHf.handsFreeActive);
  }

  // 7. PrinterState: skip liquids, break-pause on build blocks only, and placement/scan pacing.
  {
    using bematica::easyplace::detail::PrinterConfig;
    using bematica::easyplace::detail::PrinterState;

    // Liquid rules: liquid structure targets are always skipped; world liquids depend on skipLiquids.
    CHECK(PrinterState::cellReplaceable(true, false, false, true));
    CHECK(PrinterState::cellReplaceable(true, false, false, false));
    CHECK(!PrinterState::cellReplaceable(false, true, false, true));   // skip liquids ON: do not replace water/lava
    CHECK(PrinterState::cellReplaceable(false, true, false, false));   // skip liquids OFF: may place into water/lava
    CHECK(!PrinterState::cellReplaceable(true, false, true, false));   // structure wants liquid: never via Printer
    CHECK(!PrinterState::cellReplaceable(false, false, false, false)); // solid world block: never overwrite

    PrinterState st;
    // Initial state allows placement and hands-free scan.
    CHECK(st.canScanHandsFree(1000, 200));
    CHECK(st.canPlace(1000, true, false, 200));

    // Recording a hands-free scan throttles idle scans without blocking a manual placement.
    st.noteHandsFreeScan(1000);
    CHECK(!st.canScanHandsFree(1100, 200));
    CHECK(st.canScanHandsFree(1200, 200));
    CHECK(st.canPlace(1050, false, false, 200));  // manual placement not blocked by idle scan

    // Recording a placement enforces normal speed on servers for both hands-free and button-held.
    st.notePlaced(1200);
    CHECK(!st.canPlace(1350, true, false, 200));
    CHECK(!st.canPlace(1350, false, false, 200));
    CHECK(st.canPlace(1350, false, true, 100));   // local manual hold stays game-paced
    CHECK(!st.canPlace(1250, true, true, 100));   // local hands-free paced
    CHECK(st.canPlace(1300, true, true, 100));
    CHECK(st.canPlace(1400, true, false, 200));
    CHECK(st.canPlace(1400, false, false, 200));

    // Breaking a block OUTSIDE the build does not pause Printer.
    st.noteBreak(1500, false);
    CHECK(!st.isPaused(1500));
    CHECK(st.canPlace(1500, true, true, 100));

    // Breaking a block OF the build pauses Printer for kBreakPauseMs, then resumes cleanly.
    st.noteBreak(2000, true);
    CHECK(st.isPaused(2000));
    CHECK(st.isPaused(2000 + PrinterConfig::kBreakPauseMs - 1));
    CHECK(!st.canScanHandsFree(2500, 100));
    CHECK(!st.canPlace(2500, true, true, 100));
    CHECK(!st.canPlace(2500, false, true, 100));
    // A second break extends the pause window.
    st.noteBreak(2500, true);
    CHECK(st.isPaused(2000 + PrinterConfig::kBreakPauseMs));
    CHECK(!st.isPaused(2500 + PrinterConfig::kBreakPauseMs));
    CHECK(st.canPlace(2500 + PrinterConfig::kBreakPauseMs, true, true, 100));

    // Reset clears active pause and pacing.
    st.noteBreak(5000, true);
    st.reset();
    CHECK(!st.isPaused(5000));
    CHECK(st.canPlace(5000, true, false, 200));
  }

  if (failures) {
    std::printf("%d failure(s)\n", failures);
    return EXIT_FAILURE;
  }
  std::puts("easyplace_test OK");
  return EXIT_SUCCESS;
}
