#pragma once

#include "hologram.hpp"
#include "library.hpp"

#include <pl/Input.hpp>

#include <array>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace bematica {

// Where the open panel is on screen (x, y, w, h), all 0 while it is closed. Any thread.
std::array<float, 4> panelRect();

constexpr int kHudScaleMin = 50, kHudScaleMax = 150;

// Persistent HUD layout for the control panel and floating cube badge.
// Normalized positions are 0..1 fractions of the HUD surface; negative values mean default automatic placement.
struct HudLayout {
  bool locked = false;
  int panelScalePct = 100;
  int badgeScalePct = 100;
  float panelX = -1.0f;
  float panelY = -1.0f;
  float badgeX = -1.0f;
  float badgeY = -1.0f;
};

bool parseHudPos(std::string_view value, float &x, float &y);
std::string formatHudPos(float x, float y);

// Floating control panel, on screen while the Controls module is on. The header shows build progress,
// switches between the Move and Blocks tabs, collapses the panel and drags it around. Move holds the nudge,
// rotate, mirror and layer controls plus the hologram / Easy Place toggles; Blocks holds the material
// list (needed / missing / in your inventory per block, hide-done and scope toggles), which scrolls by dragging, and tapping a row ticks it off. A row's ⋯ opens the Substitute view: search
// the block list with the keyboard, take the held block, or undo.
class MaterialsPanel {
public:
  // `control` receives the same keys as the settings page: forward, back, left, right, up, down, rotate, mirror,
  // layer_down, layer_up, layers, slice_by, hologram, easyplace, lock; "scope" (value "visible" or "all", the material list's scope); and from the Substitute view "substitute" (value
  // "from>to"), "sub_held" (value: from) and "sub_undo" (value: the substituted block).
  void init(std::string moduleId, std::string modId,
            std::function<void(std::string_view key, std::string_view value)> control);
  void shutdown();

  void setContent(std::string title, std::vector<Material> materials);
  // New numbers for the same list: keeps the ticks, the scroll position and an open Substitute view.
  void setMaterials(std::vector<Material> materials);
  void setScope(bool visibleOnly);  // what the list counts: the shown layers, or the whole structure
  void setVisible(bool visible);  // whether the panel is on screen at all
  void toast(std::string text);   // short message near the top of the screen
  // `layer` counts from 0; `single` is false while every layer is shown.
  void setLayer(int layer, int layerCount, bool single);
  void setSlice(View::SliceBy sliceBy, View::Layers range, int layer, int sliceCount, std::string materialName = {});
  void setState(bool hologram, bool easyPlace, bool mirror, bool locked);
  void setProgress(size_t built, size_t total);
  // Build verifier totals, and which of its count lines the Move tab shows.
  void setVerify(const verify::Counts &counts, size_t total);
  void setVerifyLines(const hologram::VerifySettings &lines);
  void setHudLayout(const HudLayout &layout);
  HudLayout hudLayout() const;
  std::array<float, 2> currentPanelNorm() const;
  std::array<float, 2> currentBadgeNorm() const;
  void restyle();  // after the Minecraft / flat look or language changes

private:
  bool onTouch(const pl::input::TouchEvent &e);
  bool onText(const pl::input::TextInputEvent &e);
  bool onKey(const pl::input::KeyEvent &e);
  void searchLocked();
  void closeSubLocked();
  void redrawLocked();
  bool insideLocked(float x, float y) const;
  bool onButtonLocked(float x, float y) const;

  struct Control {
    float x, y, w, h;
    std::string key, value;
  };

  mutable std::recursive_mutex mu_;
  std::string moduleId_, modId_;
  std::function<void(std::string_view, std::string_view)> control_;
  int layer_ = 0, layerCount_ = 0;
  bool single_ = false;
  View::SliceBy sliceBy_ = View::SliceBy::Y;
  View::Layers range_ = View::Layers::All;
  std::string sliceMaterial_;
  bool hologram_ = false, easyPlace_ = false, mirror_ = false, locked_ = false;
  size_t built_ = 0, total_ = 0;
  verify::Counts counts_;
  size_t verifyTotal_ = 0;
  hologram::VerifySettings lines_;
  enum class Tab { Move, Blocks } tab_ = Tab::Move;
  bool collapsed_ = false;
  std::vector<Control> controls_;  // tappable buttons from the last redraw
  std::string title_;
  std::vector<Material> materials_;
  std::vector<size_t> rows_;  // indices into materials_ of the rows shown (hide-done filters some out)
  bool hideDone_ = false, scopeVisible_ = false;
  std::set<std::string> done_;
  std::string subFor_, search_;       // the block being substituted (empty: list view) and the search text
  bool typing_ = false;               // the search box has the keyboard
  std::vector<std::string> results_;  // block names matching search_
  bool visible_ = false;

  // Layout, recomputed on every redraw from the HUD surface size. px_/py_ is where the panel was dragged
  // to (negative until the first redraw places it).
  float px_ = -1, py_ = -1;
  float lastSw_ = 0, lastSh_ = 0;
  bool userMovedPanel_ = false, userMovedButton_ = false;
  bool hudLocked_ = false;
  float panelScale_ = 1.0f, badgeScale_ = 1.0f;
  float panelNormX_ = -1.0f, panelNormY_ = -1.0f;
  float badgeNormX_ = -1.0f, badgeNormY_ = -1.0f;
  float x_ = 0, y_ = 0, w_ = 0, h_ = 0, row_ = 0, headerH_ = 0, listTop_ = 0, listBottom_ = 0, scroll_ = 0;
  float itemH_ = 0;  // a Blocks-list row: name over count

  int activePointer_ = -1;
  float downX_ = 0, downY_ = 0, lastX_ = 0, lastY_ = 0;
  bool dragged_ = false, movingPanel_ = false, movingButton_ = false;

  // The floating cube button: always on screen while the panel module is on, tap to open or close the panel,
  // drag to move it. bx_/by_ is negative until the first redraw places it left of the panel.
  bool open_ = true;
  float bx_ = -1, by_ = -1, bs_ = 0;

  std::string toast_;
  uint64_t toastId_ = 0;
};

}  // namespace bematica
