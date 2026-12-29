#pragma once

#include "mesh.hpp"
#include "nbt.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

namespace pl::log {
class Logger;
}

// Easy Place: a block placement aimed at or through the hologram goes into the first unbuilt
// ghost block along the player's view, and only if the held block is the one the structure wants.
namespace bematica::easyplace {

// Hooks block placement on a background thread (see hologram::installAsync for why).
// `message` shows short feedback to the player, e.g. which block to hold.
// `layerDone` fires when Easy Place fills the last block of the shown single layer.
void installAsync(pl::log::Logger &log, std::function<void(const std::string &)> message,
                  std::function<void()> layerDone, std::function<void(bool ok, const std::string &error)> done);
void uninstall();
void setEnabled(bool enabled);
// Air build: with nothing next to a ghost block to click against, place it in mid-air anyway.
void setAirPlace(bool on);
// Auto-select: when the held block is wrong, switch to the hotbar slot that has the wanted one.
void setAutoSelect(bool on);
// Restock: when a held stack runs out, bring a matching stack from the main inventory into the hotbar.
void setRestock(bool on);
// Own worlds only: refill an empty hotbar slot from shulker boxes carried in the inventory.
void setRestockFromShulkers(bool on);
// The next block tap places nothing: `done` gets the full name of the item in the player's hand instead
// ("minecraft:cobblestone", or "" for an empty hand). Works whether Easy Place is on or not.
// Printer: fills the nearest ghost blocks in reach that the player holds or has in the hotbar.
// Runs in singleplayer / a world this device hosts; on other servers only with setPrinterOnServers.
void setPrinter(bool on);
void setPrinterOnServers(bool on);
void setPrinterHandsFree(bool on);
void setPrinterRadius(int blocks);
void setPrinterSkipLiquids(bool on);
// Creative, local world only: the in-process server sets every block of the shown structure (like /setblock).
void paste();
// True while this device runs the world's server (singleplayer or hosting).
bool inLocalWorld();
// The game's Block for `bs` with its states (turned with `view`), or its default state when those can't be applied;
// null before Easy Place's hooks are installed or for unknown blocks. Any thread.
const void *blockWithStates(const BlockState &bs, const View &view);
// Capture: the state names to look for when reading a world Block (see statesOf), e.g. every key of the Bedrock block table.
void setStateKeys(std::vector<std::string> keys);
// Adds the states of a world Block (as BlockSource::getBlock returns it) to the compound `states`. False when the layout
// of Block / BlockType could not be calibrated (no states are added). `complete` (optional) is false when the type has
// states that none of the state keys named. Render or game thread.
bool statesOf(const void *block, nbt::Tag &states, bool *complete = nullptr);
// Item name ("minecraft:cobblestone") -> count over the local player's inventory slots; false when the player or inventory
// can't be found. `levelRenderer` is the LevelRenderer the world render hook gets.
bool inventoryCounts(const void *levelRenderer, std::map<std::string, size_t> &out);
void captureHeldOnce(std::function<void(const std::string &)> done);

namespace detail {

// Delays client-side hologram rechecks after server-thread Paste so the client BlockSource has received the
// server's block updates before checkPlaced runs (preventing stale "0% built" progress and per-frame rebuild spam).
class PasteRecheck {
public:
  static constexpr int64_t kPass1DelayMs = 350;
  static constexpr int64_t kPass2DelayMs = 1200;
  static constexpr size_t kDefaultBatch = 128;
  static constexpr size_t kMaxRecorded = 262144;

  void start(const void *structureKey, std::array<int, 3> origin, const View &view) {
    clear();
    structureKey_ = structureKey;
    origin_ = origin;
    view_ = view;
    active_ = true;
  }

  void record(uint64_t packedCell) {
    if (!active_) return;
    if (cells_.size() < kMaxRecorded) cells_.push_back(packedCell);
  }

  void finishPaste(int64_t nowMs) {
    if (!active_) return;
    if (cells_.empty()) {
      clear();
      return;
    }
    pasting_ = false;
    pass_ = 1;
    cursor_ = 0;
    pass1AtMs_ = nowMs + kPass1DelayMs;
    pass2AtMs_ = nowMs + kPass2DelayMs;
  }

  void clear() {
    active_ = false;
    pasting_ = true;
    pass_ = 0;
    cursor_ = 0;
    pass1AtMs_ = 0;
    pass2AtMs_ = 0;
    structureKey_ = nullptr;
    cells_.clear();
    retry_.clear();
    placed_.clear();
  }

  bool active() const { return active_; }
  int pass() const { return pass_; }
  size_t pendingCount() const { return cells_.size(); }

  bool sameTarget(const void *structureKey, const std::array<int, 3> &origin, const View &view) const {
    return structureKey_ == structureKey && origin_ == origin && view_ == view;
  }

  // Runs one bounded tick of post-paste client recheck. Returns how many checkPlaced calls were issued.
  template <typename PlacedFn, typename CheckFn>
  size_t tick(int64_t nowMs, bool stillSameTarget, PlacedFn &&getPlaced, CheckFn &&checkPlaced,
              size_t maxBatch = kDefaultBatch) {
    if (!active_ || pasting_) return 0;
    if (!stillSameTarget) {
      clear();
      return 0;
    }
    const int64_t dueAt = pass_ == 1 ? pass1AtMs_ : pass2AtMs_;
    if (nowMs < dueAt) return 0;

    // One snapshot per pass, not per tick: the set holds every built cell (100k+), copied under the hologram lock.
    if (cursor_ == 0) placed_ = getPlaced();
    size_t sent = 0;
    while (cursor_ < cells_.size() && sent < maxBatch) {
      const uint64_t key = cells_[cursor_++];
      if (placed_.count(key) > 0) continue;
      const auto c = unpackWorld(key);
      checkPlaced(c[0], c[1], c[2]);
      if (pass_ == 1) retry_.push_back(key);
      ++sent;
    }
    if (cursor_ >= cells_.size()) {
      if (pass_ == 1 && !retry_.empty()) {
        cells_.swap(retry_);
        retry_.clear();
        cursor_ = 0;
        pass_ = 2;
      } else {
        clear();
      }
    }
    return sent;
  }

private:
  bool active_ = false;
  bool pasting_ = true;
  int pass_ = 0;
  size_t cursor_ = 0;
  int64_t pass1AtMs_ = 0;
  int64_t pass2AtMs_ = 0;
  const void *structureKey_ = nullptr;
  std::array<int, 3> origin_{};
  View view_{};
  std::vector<uint64_t> cells_;
  std::vector<uint64_t> retry_;
  std::unordered_set<uint64_t> placed_;
};

// Capabilities gated by whether this device runs the world's server (singleplayer/host) vs a remote server/Realm.
// Remote servers have no in-process ServerPlayer, so server-thread helpers stay off (never posting stuck jobs)
// while legit client-side paths (hotbar select, creative BlockPickRequest, face-driven clicks, opt-in printer) remain.
struct Capabilities {
  bool serverOrient = false;
  bool serverFacing = false;
  bool serverInventoryMove = false;
  bool serverCreativeInject = false;
  bool serverAutoSneak = false;
  bool serverPaste = false;
  bool serverShulkerRefill = false;
  bool clientHotbarSelect = false;
  bool clientPickBlock = false;
  bool clientRestock = false;
  bool printer = false;
};

inline Capabilities capabilities(bool isLocalWorld, bool printerOn, bool printerServersOn, bool hasUseOnHook,
                                 bool hasClientRestock = false, bool shulkerRefillOn = false,
                                 bool hasShulkerSigs = false) {
  return {
      .serverOrient = isLocalWorld,
      .serverFacing = isLocalWorld,
      .serverInventoryMove = isLocalWorld,
      .serverCreativeInject = isLocalWorld,
      .serverAutoSneak = isLocalWorld && hasUseOnHook,
      .serverPaste = isLocalWorld,
      .serverShulkerRefill = isLocalWorld && shulkerRefillOn && hasShulkerSigs,
      .clientHotbarSelect = true,
      .clientPickBlock = true,
      .clientRestock = hasClientRestock,
      .printer = printerOn && (isLocalWorld || printerServersOn),
  };
}

// Picks a target hotbar slot (0..8) for restocking, or -1 if none is safe.
// Prefers `selectedSlot` when empty, then any other empty hotbar slot.
// In survival, NEVER overwrites an occupied hotbar slot (especially the held item).
inline int pickRestockSlot(const std::array<bool, 9> &hotbarOccupied, int selectedSlot, bool isSurvival) {
  if (selectedSlot >= 0 && selectedSlot < 9 && !hotbarOccupied[static_cast<size_t>(selectedSlot)]) return selectedSlot;
  for (int slot = 0; slot < 9; ++slot)
    if (!hotbarOccupied[static_cast<size_t>(slot)]) return slot;
  if (isSurvival) return -1;
  return selectedSlot >= 0 && selectedSlot < 9 ? selectedSlot : -1;
}

// True for any Bedrock shulker box item name (with or without "minecraft:").
inline bool isShulkerBoxName(std::string_view name) {
  if (name.starts_with("minecraft:")) name.remove_prefix(10);
  return name == "shulker_box" || name == "undyed_shulker_box" ||
         (name.size() > 12 && name.ends_with("_shulker_box"));
}

// Validates the ItemStackNetIdVariant of a non-empty source stack before sending a client ItemStackRequest.
// Index 0 = ItemStackNetId (server id, must be > 0), 1 = ItemStackRequestId, 2 = ItemStackLegacyRequestId.
inline bool isValidSourceNetId(int32_t variantIndex, int32_t serverNetId) {
  if (variantIndex == 0) return serverNetId > 0;
  return variantIndex == 1 || variantIndex == 2;
}

// Index of the largest positive stack count (ties broken by lowest index), or -1 if none.
inline int pickBestStackIndex(const std::vector<int> &counts) {
  int best = -1, bestCount = 0;
  for (size_t i = 0; i < counts.size(); ++i)
    if (counts[i] > bestCount) {
      bestCount = counts[i];
      best = static_cast<int>(i);
    }
  return best;
}

// Deduplicates in-flight client restock requests so holding the place button on a remote server does not
// spam identical ItemStackRequests while waiting for ItemStackResponsePacket.
class RestockTracker {
public:
  static constexpr int64_t kDefaultCooldownMs = 500;

  bool inFlight(int64_t nowMs, uintptr_t itemKey, int dstSlot) const {
    return untilMs_ > nowMs && itemKey_ == itemKey && dstSlot_ == dstSlot;
  }

  void record(int64_t nowMs, uintptr_t itemKey, int srcSlot, int dstSlot, int64_t cooldownMs = kDefaultCooldownMs) {
    untilMs_ = nowMs + cooldownMs;
    itemKey_ = itemKey;
    srcSlot_ = srcSlot;
    dstSlot_ = dstSlot;
  }

  void clear() {
    untilMs_ = 0;
    itemKey_ = 0;
    srcSlot_ = -1;
    dstSlot_ = -1;
  }

  int lastSource() const { return srcSlot_; }
  int lastDest() const { return dstSlot_; }

private:
  int64_t untilMs_ = 0;
  uintptr_t itemKey_ = 0;
  int srcSlot_ = -1;
  int dstSlot_ = -1;
};

// Pure NBT shulker box extraction (host-testable conservation invariant: total before == total after + takenOut).
// Extracts up to `maxTake` items from the largest matching entry in `shulkerUserData["Items"]`.
// When `takenOut == entryCount`, the entry is erased from "Items"; otherwise its "Count" is decremented in place.
// Non-matching entries and all other shulker metadata (custom names, etc.) remain untouched.
inline const nbt::Tag *findCompoundField(const nbt::Tag &compound, std::string_view key) {
  if (compound.type != nbt::Type::Compound) return nullptr;
  for (size_t i = 0; i < compound.keys.size() && i < compound.items.size(); ++i)
    if (compound.keys[i] == key) return &compound.items[i];
  return nullptr;
}

template <typename MatchFn>
inline bool extractFromShulkerNbt(nbt::Tag &shulkerUserData, MatchFn &&matches, int maxTake, nbt::Tag &extractedOut,
                                  int &takenOut) {
  extractedOut = {};
  takenOut = 0;
  if (shulkerUserData.type != nbt::Type::Compound || maxTake <= 0) return false;

  nbt::Tag *itemsList = nullptr;
  for (size_t i = 0; i < shulkerUserData.keys.size() && i < shulkerUserData.items.size(); ++i)
    if (shulkerUserData.keys[i] == "Items") {
      itemsList = &shulkerUserData.items[i];
      break;
    }
  if (!itemsList || itemsList->type != nbt::Type::List || itemsList->listType != nbt::Type::Compound) return false;

  auto countOf = [](const nbt::Tag &entry) -> int {
    const nbt::Tag *c = findCompoundField(entry, "Count");
    if (!c || (c->type != nbt::Type::Byte && c->type != nbt::Type::Short && c->type != nbt::Type::Int)) return 0;
    return c->i > 0 && c->i <= 127 ? static_cast<int>(c->i) : 0;
  };

  std::vector<int> counts(itemsList->items.size(), 0);
  for (size_t i = 0; i < itemsList->items.size(); ++i) {
    const nbt::Tag &entry = itemsList->items[i];
    if (entry.type != nbt::Type::Compound || !matches(entry)) continue;
    counts[i] = countOf(entry);
  }
  const int best = pickBestStackIndex(counts);
  if (best < 0) return false;

  const int have = counts[static_cast<size_t>(best)];
  const int take = maxTake < have ? maxTake : have;
  nbt::Tag &entry = itemsList->items[static_cast<size_t>(best)];
  extractedOut = entry;
  for (size_t i = 0; i < extractedOut.keys.size() && i < extractedOut.items.size(); ++i)
    if (extractedOut.keys[i] == "Count") {
      extractedOut.items[i].i = take;
      break;
    }

  if (take == have) {
    itemsList->items.erase(itemsList->items.begin() + best);
  } else {
    for (size_t i = 0; i < entry.keys.size() && i < entry.items.size(); ++i)
      if (entry.keys[i] == "Count") {
        entry.items[i].i = have - take;
        break;
      }
  }
  takenOut = take;
  return true;
}

template <typename MatchFn>
inline int countMatchingInShulkerNbt(const nbt::Tag &shulkerUserData, MatchFn &&matches) {
  const nbt::Tag *itemsList = findCompoundField(shulkerUserData, "Items");
  if (!itemsList || itemsList->type != nbt::Type::List || itemsList->listType != nbt::Type::Compound) return 0;
  int total = 0;
  for (const nbt::Tag &entry : itemsList->items) {
    if (entry.type != nbt::Type::Compound || !matches(entry)) continue;
    const nbt::Tag *c = findCompoundField(entry, "Count");
    if (c && (c->type == nbt::Type::Byte || c->type == nbt::Type::Short || c->type == nbt::Type::Int) && c->i > 0)
      total += static_cast<int>(c->i);
  }
  return total;
}
struct PrinterConfig {
  static constexpr int kMinRadius = 1;
  static constexpr int kDefaultRadius = 5;
  static constexpr int kLocalMaxRadius = 10;
  static constexpr float kServerMaxRadius = 4.5f;         // normal reach on servers
  static constexpr int64_t kServerPlaceIntervalMs = 200;  // normal held-button placement speed (~4 ticks)
  static constexpr int64_t kLocalPlaceIntervalMs = 100;   // hands-free pacing in own worlds
  static constexpr int64_t kBreakPauseMs = 2000;          // short pause after breaking a block of the build

  bool enabled = false;
  bool onServers = false;   // existing per-server opt-in ("only on servers without anti-cheat"), default off
  bool handsFree = false;   // place without holding the place button, default off
  int radius = kDefaultRadius;
  bool skipLiquids = true;  // default matches existing behaviour (skip water/lava cells)
};

// Effective printer parameters after applying own-world vs remote-server rules.
struct PrinterPolicy {
  bool active = false;
  bool handsFreeActive = false;
  float reach = 0.0f;
  int64_t minIntervalMs = 0;
  bool skipLiquids = true;
};

inline PrinterPolicy printerPolicy(const PrinterConfig &cfg, bool isLocalWorld, bool hasTickHook) {
  const bool allowed = cfg.enabled && (isLocalWorld || cfg.onServers);
  const int clamped = std::clamp(cfg.radius, PrinterConfig::kMinRadius, PrinterConfig::kLocalMaxRadius);
  const float reach = isLocalWorld ? static_cast<float>(clamped)
                                   : std::min(static_cast<float>(clamped), PrinterConfig::kServerMaxRadius);
  return {
      .active = allowed,
      .handsFreeActive = allowed && cfg.handsFree && hasTickHook,
      .reach = reach,
      .minIntervalMs = isLocalWorld ? PrinterConfig::kLocalPlaceIntervalMs : PrinterConfig::kServerPlaceIntervalMs,
      .skipLiquids = cfg.skipLiquids,
  };
}

// Tracks break-pause and placement pacing for Printer (hands-free and server rate cap).
class PrinterState {
public:
  // Breaking a block of the build briefly pauses automatic placement so it is not immediately replaced.
  void noteBreak(int64_t nowMs, bool inBuild, int64_t pauseMs = PrinterConfig::kBreakPauseMs) {
    if (!inBuild) return;
    const int64_t until = nowMs + pauseMs;
    if (until > pausedUntilMs_) pausedUntilMs_ = until;
  }

  bool isPaused(int64_t nowMs) const { return pausedUntilMs_ > 0 && nowMs < pausedUntilMs_; }

  bool canScanHandsFree(int64_t nowMs, int64_t minIntervalMs) const {
    if (isPaused(nowMs)) return false;
    if (lastPlaceMs_ > 0 && (nowMs - lastPlaceMs_) < minIntervalMs) return false;
    return lastScanMs_ == 0 || (nowMs - lastScanMs_) >= minIntervalMs;
  }

  void noteHandsFreeScan(int64_t nowMs) { lastScanMs_ = nowMs; }

  // Hands-free always enforces break-pause and `minIntervalMs`. Button-held printer respects break-pause,
  // and on remote servers also enforces `minIntervalMs` so it never exceeds normal placement speed.
  bool canPlace(int64_t nowMs, bool handsFree, bool isLocalWorld, int64_t minIntervalMs) const {
    if (isPaused(nowMs)) return false;
    if (!handsFree && isLocalWorld) return true;
    return lastPlaceMs_ == 0 || (nowMs - lastPlaceMs_) >= minIntervalMs;
  }

  void notePlaced(int64_t nowMs) { lastPlaceMs_ = nowMs; }

  void reset() {
    pausedUntilMs_ = 0;
    lastPlaceMs_ = 0;
    lastScanMs_ = 0;
  }

  // Printer never places liquid blocks (buckets); world liquid cells are skipped unless skipLiquids is false.
  static bool cellReplaceable(bool worldIsAir, bool worldIsLiquid, bool wantsLiquidBlock, bool skipLiquids) {
    if (wantsLiquidBlock) return false;
    if (worldIsAir) return true;
    return !skipLiquids && worldIsLiquid;
  }

private:
  int64_t pausedUntilMs_ = 0;
  int64_t lastPlaceMs_ = 0;
  int64_t lastScanMs_ = 0;
};

}  // namespace detail

}  // namespace bematica::easyplace
