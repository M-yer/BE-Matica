#pragma once

#include "mesh.hpp"
#include "nbt.hpp"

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
// The next block tap places nothing: `done` gets the full name of the item in the player's hand instead
// ("minecraft:cobblestone", or "" for an empty hand). Works whether Easy Place is on or not.
// Printer: holding the place button fills the nearest ghost blocks in reach that the player holds or has in the hotbar.
// Runs in singleplayer / a world this device hosts; on other servers only with setPrinterOnServers.
void setPrinter(bool on);
void setPrinterOnServers(bool on);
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
    return structureKey_ == structureKey && origin_ == origin && view_.rotation == view.rotation &&
           view_.mirror == view.mirror && view_.layers == view.layers && view_.layer == view.layer;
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
  bool clientHotbarSelect = false;
  bool clientPickBlock = false;
  bool printer = false;
};

inline Capabilities capabilities(bool isLocalWorld, bool printerOn, bool printerServersOn, bool hasUseOnHook) {
  return {
      .serverOrient = isLocalWorld,
      .serverFacing = isLocalWorld,
      .serverInventoryMove = isLocalWorld,
      .serverCreativeInject = isLocalWorld,
      .serverAutoSneak = isLocalWorld && hasUseOnHook,
      .serverPaste = isLocalWorld,
      .clientHotbarSelect = true,
      .clientPickBlock = true,
      .printer = printerOn && (isLocalWorld || printerServersOn),
  };
}

}  // namespace detail

}  // namespace bematica::easyplace
