// Host-side regression test for MaterialsPanel touch routing, layout fitting, and lifetime safety (BUG-01/02/10/12).
#include "library.hpp"

#include <pl/Input.hpp>
#include <pl/ModMenu.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#define private public
#include "materials_panel.hpp"
#undef private

#include "i18n.hpp"
#include "icons.hpp"
#include "skin.hpp"

namespace mm = pl::modmenu;

namespace {

int failures = 0;
#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
      ++failures;                                                      \
    }                                                                  \
  } while (0)

std::mutex gMu;
mm::HudSurfaceSize gSurface{2400, 1080};
std::vector<mm::DrawCommand> gCmds;
pl::input::TouchCallback gTouch;
pl::input::TextInputCallback gText;
pl::input::KeyCallback gKey;
bool gInWorld = true;
bool gInstalled = true;
bool gSkinAvail = false;
bool gOreUi = false;
int gMenuOpens = 0;
int gKeyboardShows = 0;
int gKeyboardHides = 0;

}  // namespace

namespace pl::modmenu {
bool registerImage(std::string_view, std::span<const unsigned char>, int, int) { return true; }
void submitDrawCommands(std::string_view, std::span<const DrawCommand> cmds) {
  std::lock_guard lock(gMu);
  gCmds.assign(cmds.begin(), cmds.end());
}
HudSurfaceSize getHudSurfaceSize() { return gSurface; }
void requestOpenMenu() { ++gMenuOpens; }
}  // namespace pl::modmenu

namespace pl::input {
void registerTouchCallback(TouchCallback cb) { gTouch = std::move(cb); }
void registerKeyCallback(KeyCallback cb) { gKey = std::move(cb); }
void registerTextInputCallback(TextInputCallback cb) { gText = std::move(cb); }
void showKeyboard() { ++gKeyboardShows; }
void hideKeyboard() { ++gKeyboardHides; }
}  // namespace pl::input

namespace bematica::hologram {
bool inWorld() { return gInWorld; }
bool installed() { return gInstalled; }
}  // namespace bematica::hologram

namespace bematica::skin {
void load() {}
void setEnabled(bool) {}
void setStyle(Style s) { gOreUi = s == Style::OreUi; }
bool oreUi() { return gOreUi; }
bool available() { return gSkinAvail; }
int textScale(float fontPx) { return std::max(1, static_cast<int>(std::lround(fontPx / 10.0f))); }
int boxScale(int scale) { return std::max(1, (scale + 1) / 2); }
float textWidth(const std::string &s, int scale) { return static_cast<float>(s.size() * 6 * scale); }
float lineHeight(int scale) { return static_cast<float>(8 * scale); }
void drawText(std::vector<mm::DrawCommand> &cmds, float x, float y, int scale, uint32_t color, const std::string &s, bool) {
  mm::DrawCommand cmd;
  cmd.type = mm::DrawCommandType::Text;
  cmd.x = x; cmd.y = y; cmd.w = textWidth(s, scale); cmd.h = lineHeight(scale);
  cmd.color = color; cmd.size = float(scale); cmd.text = s;
  cmds.push_back(std::move(cmd));
}
bool drawBox(std::vector<mm::DrawCommand> &cmds, Box, float x, float y, float w, float h, int) {
  mm::DrawCommand cmd;
  cmd.type = mm::DrawCommandType::RectFilled;
  cmd.x = x; cmd.y = y; cmd.w = w; cmd.h = h; cmd.color = 0xFF313233;
  cmds.push_back(std::move(cmd));
  return true;
}
}  // namespace bematica::skin

namespace bematica::icons {
std::string image(Icon icon, int px, uint32_t) { return "icon_" + std::to_string(int(icon)) + "_" + std::to_string(px); }
std::string badge(Icon icon, int px, uint32_t, uint32_t, uint32_t) {
  return "badge_" + std::to_string(int(icon)) + "_" + std::to_string(px);
}
}  // namespace bematica::icons

namespace {

bool tap(float x, float y, int pointerId = 0) {
  const bool d = gTouch({0, pointerId, x, y});
  const bool u = gTouch({1, pointerId, x, y});
  return d && u;
}

const bematica::MaterialsPanel::Control *findControl(const bematica::MaterialsPanel &p, std::string_view key,
                                                     std::string_view value = {}) {
  for (const auto &c : p.controls_)
    if (c.key == key && (value.empty() || c.value == value)) return &c;
  return nullptr;
}

}  // namespace

int main() {
  std::vector<std::pair<std::string, std::string>> events;
  bematica::MaterialsPanel panel;
  gSurface = {0, 0};  // simulate startup before HUD surface is ready
  panel.init("bematica.controls", "bematica", [&](std::string_view k, std::string_view v) {
    events.emplace_back(std::string(k), std::string(v));
  });
  panel.setContent("very_long_medieval_castle_schematic_name_2026", {
      {"stripped_spruce_wood", 123456, "", 123400, 1280, true},
      {"spruce_planks", 5134, "", 5100, 512, true},
      {"spruce_stairs", 651, "oak_stairs", 651, 0, true},
  });
  panel.setProgress(100, 100);
  panel.setLayer(2, 12, true);
  panel.setState(true, false, false, false);
  panel.setVisible(true);

  // Surface becomes real landscape size before first tap: onTouch must re-lay out before hit-testing.
  gSurface = {2400, 1080};
  // Tap outside panel must return false (pass to game).
  CHECK(!gTouch({0, 0, 10.0f, 10.0f}));
  CHECK(panel.lastSw_ == 2400 && panel.lastSh_ == 1080);

  // Every Move tab control must consume the tap and fire the right key.
  for (const char *key : {"forward", "back", "left", "right", "move", "up", "down", "rotate", "mirror",
                          "layer_down", "layer_up", "layers", "slice_by", "hologram", "easyplace", "lock"}) {
    events.clear();
    const auto *c = findControl(panel, key);
    CHECK(c != nullptr);
    if (!c) continue;
    CHECK(tap(c->x + c->w / 2, c->y + c->h / 2));
    CHECK(events.size() == 1 && events[0].first == key);
  }

  // Extended slice modes (X, Z, Material) and ranges (Single, UpTo, From, All) cycle properly on the Move tab.
  {
    panel.setSlice(bematica::View::SliceBy::X, bematica::View::Layers::UpTo, 1, 8);
    events.clear();
    const auto *by = findControl(panel, "slice_by");
    CHECK(by != nullptr && by->value == "z");
    if (by) CHECK(tap(by->x + by->w / 2, by->y + by->h / 2));
    CHECK(events.size() == 1 && events[0].first == "slice_by" && events[0].second == "z");

    const auto *rangeBtn = findControl(panel, "layers", "from");
    CHECK(rangeBtn != nullptr);
    if (rangeBtn) {
      events.clear();
      CHECK(tap(rangeBtn->x + rangeBtn->w / 2, rangeBtn->y + rangeBtn->h / 2));
      CHECK(events.size() == 1 && events[0].first == "layers" && events[0].second == "from");
    }

    panel.setSlice(bematica::View::SliceBy::Material, bematica::View::Layers::From, 0, 5,
                   "waxed_weathered_cut_copper_stairs");
    const auto *byMat = findControl(panel, "slice_by");
    CHECK(byMat != nullptr && byMat->value == "y");
    const auto *allRange = findControl(panel, "layers", "all");
    CHECK(allRange != nullptr);
    panel.setLayer(2, 12, true);  // restore for remaining checks
  }

  // Move tab body button with small thumb jitter (~18 px) must still activate (not silently cancelled as drag).
  {
    events.clear();
    const auto *here = findControl(panel, "move");
    CHECK(here != nullptr);
    if (here) {
      const float cx = here->x + here->w / 2, cy = here->y + here->h / 2;
      CHECK(gTouch({0, 0, cx, cy}));
      CHECK(gTouch({2, 0, cx + 18.0f, cy + 4.0f}));
      CHECK(gTouch({1, 0, cx + 18.0f, cy + 4.0f}));
      CHECK(events.size() == 1 && events[0].first == "move");
    }
  }

  // Stuck activePointer_ recovery: an interrupted DOWN without UP must not block the next tap.
  {
    events.clear();
    const auto *rot = findControl(panel, "rotate");
    CHECK(rot != nullptr);
    if (rot) {
      CHECK(gTouch({0, 0, rot->x + rot->w / 2, rot->y + rot->h / 2}));  // never gets UP
      const auto *mir = findControl(panel, "mirror");
      CHECK(mir != nullptr);
      if (mir) {
        CHECK(tap(mir->x + mir->w / 2, mir->y + mir->h / 2, 1));
        CHECK(events.size() == 1 && events[0].first == "mirror");
      }
    }
  }

  // !inWorld() when installed() == true passes taps through (menus); when installed() == false consumes taps (version toast).
  {
    const auto *here = findControl(panel, "move");
    CHECK(here != nullptr);
    if (here) {
      gInWorld = false;
      gInstalled = true;
      CHECK(!gTouch({0, 0, here->x + here->w / 2, here->y + here->h / 2}));
      gInstalled = false;
      events.clear();
      CHECK(tap(here->x + here->w / 2, here->y + here->h / 2));
      CHECK(events.size() == 1 && events[0].first == "move");
      gInWorld = true;
      gInstalled = true;
    }
  }

  // Cube badge closes panel; taps on panel area then pass through to game; second badge tap reopens it.
  CHECK(tap(panel.bx_ + panel.bs_ / 2, panel.by_ + panel.bs_ / 2));
  CHECK(!panel.open_);
  CHECK(!gTouch({0, 0, panel.x_ + panel.w_ / 2, panel.y_ + panel.h_ / 2}));
  CHECK(tap(panel.bx_ + panel.bs_ / 2, panel.by_ + panel.bs_ / 2));
  CHECK(panel.open_);

  // Blocks tab: switch tab, check Controls own std::string across setMaterials(), open Substitute view, search & pick.
  {
    const auto *blocksTab = findControl(panel, "_tab", "blocks");
    CHECK(blocksTab != nullptr);
    if (blocksTab) CHECK(tap(blocksTab->x + blocksTab->w / 2, blocksTab->y + blocksTab->h / 2));
    const auto *sub = findControl(panel, "_sub", "spruce_stairs");
    CHECK(sub != nullptr);
    if (sub) {
      const float sx = sub->x + sub->w / 2, sy = sub->y + sub->h / 2;
      // Mutate materials_ before tapping to verify Control::value is owned (no dangling pointer).
      panel.setMaterials({
          {"stripped_spruce_wood", 123456, "", 123000, 1280, true},
          {"spruce_planks", 5134, "", 5000, 512, true},
          {"spruce_stairs", 651, "oak_stairs", 600, 0, true},
      });
      CHECK(tap(sx, sy));
      CHECK(panel.subFor_ == "spruce_stairs");
      CHECK(gKeyboardShows > 0);
      CHECK(panel.onText({"stone"}));
      CHECK(!panel.results_.empty());
      const auto *pick = findControl(panel, "_pick");
      CHECK(pick != nullptr);
      if (pick) {
        events.clear();
        const std::string picked = pick->value;
        CHECK(tap(pick->x + pick->w / 2, pick->y + pick->h / 2));
        CHECK(events.size() == 1 && events[0].first == "substitute" && events[0].second == "spruce_stairs>" + picked);
      }
    }
  }

  // Layout bounds audit (BUG-02 & BUG-10) across Flat, Minecraft, Ore UI and 1280x720 + 2400x1080.
  for (const mm::HudSurfaceSize sz : {mm::HudSurfaceSize{1280, 720}, mm::HudSurfaceSize{2400, 1080}}) {
    gSurface = sz;
    for (int mode = 0; mode < 3; ++mode) {
      gSkinAvail = mode != 0;
      gOreUi = mode == 2;
      panel.tab_ = bematica::MaterialsPanel::Tab::Move;
      panel.restyle();
      // D-pad "Here" button must sit strictly between left and right arrows and between forward and back arrows.
      const auto *here = findControl(panel, "move");
      const auto *left = findControl(panel, "left");
      const auto *right = findControl(panel, "right");
      const auto *fwd = findControl(panel, "forward");
      const auto *back = findControl(panel, "back");
      CHECK(here && left && right && fwd && back);
      if (here && left && right && fwd && back) {
        CHECK(left->x + left->w <= here->x + 0.5f);
        CHECK(here->x + here->w <= right->x + 0.5f);
        CHECK(fwd->y + fwd->h <= here->y + 0.5f);
        CHECK(here->y + here->h <= back->y + 0.5f);
        CHECK(right->x + right->w <= panel.x_ + panel.w_);
      }
      // Blocks tab: zero text draw commands may overflow into the ⋯ button column or past the panel right edge.
      panel.tab_ = bematica::MaterialsPanel::Tab::Blocks;
      panel.restyle();
      const auto *sub = findControl(panel, "_sub");
      CHECK(sub != nullptr);
      if (sub) {
        std::lock_guard lock(gMu);
        for (const auto &cmd : gCmds) {
          if (cmd.type != mm::DrawCommandType::Text) continue;
          if (cmd.y >= panel.listTop_ && cmd.y <= panel.listBottom_) {
            const float rightEdge = cmd.x + (gSkinAvail ? cmd.w : cmd.size * 0.5f * cmd.text.size());
            CHECK(rightEdge <= sub->x + 2.0f);
          }
        }
      }
    }
  }

  // HUD layout: move, persist, lock, scale (panel and badge independently), and localized rendering.
  {
    float px = -1.0f, py = -1.0f;
    CHECK(bematica::parseHudPos("0.2500,0.5000", px, py) && std::fabs(px - 0.25f) < 0.001f && std::fabs(py - 0.50f) < 0.001f);
    CHECK(bematica::formatHudPos(0.25f, 0.5f) == "0.2500,0.5000");
    CHECK(!bematica::parseHudPos("", px, py));
    CHECK(!bematica::parseHudPos("-0.1,0.5", px, py));
    CHECK(!bematica::parseHudPos("abc,0.5", px, py));
    CHECK(bematica::formatHudPos(-1.0f, 0.5f).empty());

    gSurface = {2400, 1080};
    gSkinAvail = true;
    gOreUi = true;
    panel.tab_ = bematica::MaterialsPanel::Tab::Move;
    panel.setHudLayout({});
    const float baseW = panel.w_;
    const float baseBs = panel.bs_;

    // Independent scaling: panel shrinks without changing badge, badge grows without changing panel.
    bematica::HudLayout scaled;
    scaled.panelScalePct = 70;
    scaled.badgeScalePct = 100;
    panel.setHudLayout(scaled);
    CHECK(panel.w_ < baseW * 0.85f);
    CHECK(std::fabs(panel.bs_ - baseBs) <= 1.0f);

    scaled.panelScalePct = 100;
    scaled.badgeScalePct = 140;
    panel.setHudLayout(scaled);
    CHECK(std::fabs(panel.w_ - baseW) <= 1.0f);
    CHECK(panel.bs_ > baseBs * 1.25f);

    // Out-of-range scales are clamped to [50, 150].
    scaled.panelScalePct = 10;
    scaled.badgeScalePct = 400;
    panel.setHudLayout(scaled);
    CHECK(panel.hudLayout().panelScalePct == bematica::kHudScaleMin);
    CHECK(panel.hudLayout().badgeScalePct == bematica::kHudScaleMax);

    // Dragging panel header when unlocked moves panel and emits hud_panel_pos on release.
    panel.setHudLayout({});
    const float startPx = panel.x_, startPy = panel.y_;
    const float hx = panel.x_ + panel.headerH_ * 0.5f, hy = panel.y_ + panel.headerH_ * 0.5f;
    events.clear();
    CHECK(gTouch({0, 0, hx, hy}));
    CHECK(gTouch({2, 0, hx + 200.0f, hy + 120.0f}));
    CHECK(gTouch({1, 0, hx + 200.0f, hy + 120.0f}));
    CHECK(panel.x_ > startPx + 100.0f && panel.y_ > startPy + 60.0f);
    CHECK(events.size() == 1 && events[0].first == "hud_panel_pos");
    float savedPx = -1.0f, savedPy = -1.0f;
    CHECK(bematica::parseHudPos(events[0].second, savedPx, savedPy));

    // Dragging floating badge when unlocked moves badge and emits hud_badge_pos on release.
    const float startBx = panel.bx_, startBy = panel.by_;
    const float bCx = panel.bx_ + panel.bs_ * 0.5f, bCy = panel.by_ + panel.bs_ * 0.5f;
    events.clear();
    CHECK(gTouch({0, 0, bCx, bCy}));
    CHECK(gTouch({2, 0, bCx + 180.0f, bCy + 160.0f}));
    CHECK(gTouch({1, 0, bCx + 180.0f, bCy + 160.0f}));
    CHECK(panel.bx_ > startBx + 100.0f && panel.by_ > startBy + 80.0f);
    CHECK(events.size() == 1 && events[0].first == "hud_badge_pos");
    float savedBx = -1.0f, savedBy = -1.0f;
    CHECK(bematica::parseHudPos(events[0].second, savedBx, savedBy));

    // Restoring normalized positions across screen sizes keeps panel & badge clamped on screen.
    gSurface = {1280, 720};
    bematica::HudLayout restored;
    restored.panelX = savedPx;
    restored.panelY = savedPy;
    restored.badgeX = savedBx;
    restored.badgeY = savedBy;
    panel.setHudLayout(restored);
    CHECK(panel.x_ >= 0.0f && panel.x_ + panel.w_ <= 1280.5f);
    CHECK(panel.y_ >= 0.0f && panel.y_ + panel.headerH_ <= 720.5f);
    CHECK(panel.bx_ >= 0.0f && panel.bx_ + panel.bs_ <= 1280.5f);
    CHECK(panel.by_ >= 0.0f && panel.by_ + panel.bs_ <= 720.5f);

    // Locking HUD blocks dragging both panel header and badge, while badge tap still toggles open_.
    gSurface = {2400, 1080};
    restored.locked = true;
    panel.setHudLayout(restored);
    const float lockPx = panel.x_, lockPy = panel.y_, lockBx = panel.bx_, lockBy = panel.by_;
    events.clear();
    CHECK(gTouch({0, 0, lockPx + 20.0f, lockPy + panel.headerH_ * 0.5f}));
    CHECK(gTouch({2, 0, lockPx + 260.0f, lockPy + 200.0f}));
    CHECK(gTouch({1, 0, lockPx + 260.0f, lockPy + 200.0f}));
    CHECK(std::fabs(panel.x_ - lockPx) < 0.5f && std::fabs(panel.y_ - lockPy) < 0.5f);
    CHECK(events.empty());

    CHECK(gTouch({0, 0, lockBx + panel.bs_ * 0.5f, lockBy + panel.bs_ * 0.5f}));
    CHECK(gTouch({2, 0, lockBx + 260.0f, lockBy + 200.0f}));
    CHECK(gTouch({1, 0, lockBx + 260.0f, lockBy + 200.0f}));
    CHECK(std::fabs(panel.bx_ - lockBx) < 0.5f && std::fabs(panel.by_ - lockBy) < 0.5f);
    CHECK(panel.open_);  // dragging far off a locked badge neither moves it nor accidentally toggles the panel
    CHECK(tap(lockBx + panel.bs_ * 0.5f, lockBy + panel.bs_ * 0.5f));
    CHECK(!panel.open_);  // direct badge tap still toggles panel while HUD is locked
    CHECK(tap(lockBx + panel.bs_ * 0.5f, lockBy + panel.bs_ * 0.5f));
    CHECK(panel.open_);

    // Localized rendering: Chinese verifier progress line still displays "built / total" and translated labels.
    bematica::i18n::setLang(bematica::i18n::Lang::Chinese);
    panel.setHudLayout({});
    panel.setVerify({.missing = 22, .correct = 12, .wrongType = 1, .wrongState = 2, .extra = 3}, 40);
    panel.tab_ = bematica::MaterialsPanel::Tab::Move;
    panel.restyle();
    bool sawChineseRotate = false, sawProgressRatio = false;
    {
      std::lock_guard lock(gMu);
      for (const auto &cmd : gCmds) {
        if (cmd.type != mm::DrawCommandType::Text) continue;
        if (cmd.text.find("旋转") != std::string::npos) sawChineseRotate = true;
        if (cmd.text == "12 / 40") sawProgressRatio = true;
      }
    }
    CHECK(sawChineseRotate);
    CHECK(sawProgressRatio);
    bematica::i18n::setLang(bematica::i18n::Lang::English);
  }

  if (failures) std::_Exit(1);
  std::printf("panel_test: ok\n");
  std::_Exit(0);  // MaterialsPanel::init detaches the skin-load thread
}
