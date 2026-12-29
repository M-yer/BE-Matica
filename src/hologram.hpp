#pragma once

#include "capture.hpp"
#include "guides.hpp"
#include "mcstructure.hpp"
#include "mesh.hpp"
#include "verify.hpp"

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <unordered_set>
#include <string>

namespace pl::log {
class Logger;
}

namespace bematica::hologram {

// Finds the game functions and hooks world rendering on a background thread: scanning the game
// takes seconds, and blocking the loading screen that long makes Android kill the app.
// `done` reports success, or why this Minecraft version isn't supported.
void installAsync(pl::log::Logger &log, std::function<void(bool ok, const std::string &error)> done);
void uninstall();

// The first "minecraft:..." string field of a game object (BlockType, Item), found by scanning its first 0x200 bytes the
// first time; `offset` keeps where (one per object kind, -1 = not found yet). "" if none.
std::string nameField(const void *obj, std::atomic<int> &offset);

// Shows `s` in the world. If `atPlayer` is set, it is placed at the player's feet on the next frame.
void show(std::shared_ptr<const Structure> s, bool atPlayer);
void moveToPlayer();
void setOrigin(std::array<int, 3> origin);  // world position of the structure's minimum corner
// Called on the render thread whenever the structure's origin changes (moves, or placed at the player).
void setOriginListener(std::function<void(std::array<int, 3> origin)> listener);
void nudge(int dx, int dy, int dz);
// Moves along the player's view, snapped to X or Z: `forward` away from the player, `right` to their right.
void nudgeView(int forward, int right);
void setView(const View &view);
void setVisible(bool visible);
void setOpacity(float alpha);  // 0..1
void setOutlines(bool on);     // light blue edges on every ghost block
void setFill(bool on);         // tinted faces on every ghost block
void setGuides(const guides::Settings &guides);
// Build verifier: built cells that differ from the structure get a translucent marker with an outline (red wrong block,
// yellow wrong orientation, magenta block where the structure wants air). Off, only same-block cells count as built.
struct VerifySettings {
  bool on = true, wrongBlock = true, wrongOrientation = true, extra = true;  // which markers are drawn
  bool progressLine = true;                                                  // panel: "Progress x / y"
  int fillOpacity = 30, outlineOpacity = 100;                                // 0..100
};
void setVerify(const VerifySettings &v);
// Called on the render thread when the scan's totals change; `total` is the blocks the structure wants in the shown layers.
void setVerifyListener(std::function<void(const verify::Counts &counts, size_t total)> listener);
// A block was just placed at this world position: drop its ghost if it now matches the structure.
void checkPlaced(int x, int y, int z);
// Called on the render thread whenever the count of correctly built blocks (of those shown) changes.
void setProgressListener(std::function<void(size_t built, size_t total)> listener);

// The world cells the hologram found built (packWorld), over every layer of the structure, not only the shown ones.
std::unordered_set<uint64_t> placedCells();
// Called on the render thread (about once a second) with the item counts of the local player's inventory when they change.
void setInventoryListener(std::function<void(const std::map<std::string, size_t> &items)> listener);

// Capture. The selection is drawn in the world as a box; either corner can be unset.
void setSelection(const std::optional<std::array<int, 3>> &p1, const std::optional<std::array<int, 3>> &p2);
// The block the player stands in (feet), from the camera.
bool playerCell(std::array<int, 3> &cell);
// The last block the crosshair pointed at (kept while a menu is open).
bool lookedCell(std::array<int, 3> &cell);
struct CaptureOutcome {
  bool ok = false;
  std::string error;  // why nothing was captured
  Structure structure;
  std::string note;   // limits that applied to a successful capture
};
// Reads `box` from the world on the render thread, a few milliseconds per frame. `progress` gets (cells read, total) every
// ~10 %; `done` is called once, on the render thread. False when a capture is already running or the hook is not ready.
bool startCapture(const Box &box, std::function<void(size_t done, size_t total)> progress,
                  std::function<void(CaptureOutcome &&)> done);

// What the player is looking at, for the look-at card. `want` is the structure's block at that cell when `inside`.
struct LookInfo {
  bool valid = false;  // false when nothing is under the crosshair, or it can't be read
  std::string name;    // display name of the block under the crosshair ("Air" for air)
  std::string want;
  bool inside = false, match = false;
  std::string note;  // replaces the "Wants" line: why the ghost block under the crosshair isn't placed
};
// Called on the render thread when the block under the crosshair changes. Null turns the reads off.
void setLookListener(std::function<void(const LookInfo &info)> listener);

// What's shown right now, for Easy Place. `structure` is null when nothing is shown.
struct Snapshot {
  std::shared_ptr<const Structure> structure;
  std::array<int, 3> origin{};
  View view;
  Vec3f camera{};  // last rendered camera position
  bool haveCamera = false;
};
Snapshot snapshot();

// True while the game is drawing a world (the RenderLevel hook ran in the last half second); false on menus.
bool inWorld();

// False when this game version isn't supported: then inWorld() can't tell a world from a menu and is always false.
bool installed();

}  // namespace bematica::hologram
