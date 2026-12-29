#include <atomic>
#include <cstring>
#include "materials_panel.hpp"

#include "blockmap.hpp"
#include "hologram.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "itemmap.hpp"
#include "library.hpp"
#include "skin.hpp"

#include <pl/ModMenu.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace bematica {

namespace mm = pl::modmenu;

namespace {

// Android MotionEvent actions.
constexpr int kDown = 0, kUp = 1, kMove = 2, kCancel = 3, kPointerDown = 5, kPointerUp = 6;

// "stripped_spruce_wood" -> "Stripped Spruce Wood", close to the game's own item names.
std::string displayName(std::string_view id) {
  std::string s(id.substr(id.rfind(':') + 1));
  bool start = true;
  for (char &c : s) {
    if (c == '_') c = ' ';
    else if (start) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    start = c == ' ';
  }
  return s;
}

}  // namespace

bool parseHudPos(std::string_view value, float &x, float &y) {
  const size_t comma = value.find(',');
  if (comma == std::string_view::npos) return false;
  const std::string sx(value.substr(0, comma)), sy(value.substr(comma + 1));
  if (sx.empty() || sy.empty()) return false;
  char *endX = nullptr, *endY = nullptr;
  const float vx = std::strtof(sx.c_str(), &endX), vy = std::strtof(sy.c_str(), &endY);
  if (!endX || *endX != '\0' || !endY || *endY != '\0' || !std::isfinite(vx) || !std::isfinite(vy)) return false;
  if (vx < 0.0f || vy < 0.0f) return false;
  x = std::clamp(vx, 0.0f, 1.0f);
  y = std::clamp(vy, 0.0f, 1.0f);
  return true;
}

std::string formatHudPos(float x, float y) {
  if (x < 0.0f || y < 0.0f || !std::isfinite(x) || !std::isfinite(y)) return {};
  char buf[48];
  std::snprintf(buf, sizeof buf, "%.4f,%.4f", std::clamp(x, 0.0f, 1.0f), std::clamp(y, 0.0f, 1.0f));
  return buf;
}

void MaterialsPanel::init(std::string moduleId, std::string modId,
                          std::function<void(std::string_view, std::string_view)> control) {
  moduleId_ = std::move(moduleId);
  modId_ = std::move(modId);
  control_ = std::move(control);
  pl::input::registerTouchCallback([this](const pl::input::TouchEvent &e) { return onTouch(e); });
  pl::input::registerTextInputCallback([this](const pl::input::TextInputEvent &e) { return onText(e); });
  pl::input::registerKeyCallback([this](const pl::input::KeyEvent &e) { return onKey(e); });
  std::thread([this] {  // reads the game's font and textures; the panel keeps its flat look until they are in
    // The mod starts before the game's apk is mapped into the process, so keep looking for a minute.
    for (int tries = 0; tries < 30 && !skin::available(); ++tries) {
      if (tries) std::this_thread::sleep_for(std::chrono::seconds(2));
      skin::load();
    }
    std::lock_guard lock(mu_);
    redrawLocked();
  }).detach();
}

void MaterialsPanel::searchLocked() {
  results_.clear();
  std::string needle;
  for (unsigned char c : search_) needle += c == ' ' ? '_' : static_cast<char>(std::tolower(c));
  if (needle.empty()) return;
  for (const auto &b : BlockMap::bedrockBlocks()) {
    std::string name = b.name.substr(b.name.rfind(':') + 1);
    if (name.find(needle) == std::string::npos || name == "air" || name == "structure_void" || name == subFor_) continue;
    results_.push_back(std::move(name));
  }
  // Names starting with the search come first: "stone" before "cobblestone".
  std::stable_partition(results_.begin(), results_.end(), [&](const std::string &n) { return n.rfind(needle, 0) == 0; });
}

void MaterialsPanel::closeSubLocked() {
  if (typing_) pl::input::hideKeyboard();
  typing_ = false;
  subFor_.clear();
  search_.clear();
  results_.clear();
  scroll_ = 0;
}

bool MaterialsPanel::onText(const pl::input::TextInputEvent &e) {
  std::lock_guard lock(mu_);
  if (!typing_) return false;
  search_ += e.text.c_str();
  searchLocked();
  scroll_ = 0;
  redrawLocked();
  return true;
}

// Android key codes: DEL (backspace) 67, ENTER 66, BACK 4. A hardware keyboard (scrcpy) types through here too.
bool MaterialsPanel::onKey(const pl::input::KeyEvent &e) {
  std::lock_guard lock(mu_);
  if (!typing_) return false;
  if (!e.isKeyDown) return true;
  if (e.keyCode == 67) {
    while (!search_.empty() && (static_cast<unsigned char>(search_.back()) & 0xC0) == 0x80) search_.pop_back();
    if (!search_.empty()) search_.pop_back();
  } else if (e.keyCode == 66 || e.keyCode == 4) {
    typing_ = false;
    pl::input::hideKeyboard();
  } else if (e.unicodeChar >= 32 && e.unicodeChar < 127) {
    search_ += static_cast<char>(e.unicodeChar);
  } else {
    return true;
  }
  searchLocked();
  scroll_ = 0;
  redrawLocked();
  return true;
}

void MaterialsPanel::shutdown() {
  std::lock_guard lock(mu_);
  visible_ = false;
  activePointer_ = -1;
  dragged_ = movingPanel_ = movingButton_ = false;
  redrawLocked();
}

void MaterialsPanel::setContent(std::string title, std::vector<Material> materials) {
  std::lock_guard lock(mu_);
  title_ = std::move(title);
  materials_ = std::move(materials);
  done_.clear();
  closeSubLocked();
  redrawLocked();
}

void MaterialsPanel::setMaterials(std::vector<Material> materials) {
  std::lock_guard lock(mu_);
  if (materials == materials_) return;
  materials_ = std::move(materials);
  if (visible_ && open_ && !collapsed_ && tab_ == Tab::Blocks) redrawLocked();
}

void MaterialsPanel::setScope(bool visibleOnly) {
  std::lock_guard lock(mu_);
  scopeVisible_ = visibleOnly;
  redrawLocked();
}

void MaterialsPanel::setVisible(bool visible) {
  std::lock_guard lock(mu_);
  visible_ = visible;
  if (!visible_) {
    activePointer_ = -1;
    dragged_ = movingPanel_ = movingButton_ = false;
  }
  redrawLocked();
}

void MaterialsPanel::toast(std::string text) {
  uint64_t id;
  {
    std::lock_guard lock(mu_);
    if (text == toast_) return;  // repeated taps keep the current message
    sessionLog().write('I', "Toast: " + text);
    toast_ = std::move(text);
    id = ++toastId_;
    redrawLocked();
  }
  std::thread([this, id] {
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    std::lock_guard lock(mu_);
    if (toastId_ != id) return;
    toast_.clear();
    redrawLocked();
  }).detach();
}

void MaterialsPanel::setLayer(int layer, int layerCount, bool single) {
  setSlice(View::SliceBy::Y, single ? View::Layers::Single : View::Layers::All, layer, layerCount);
}

void MaterialsPanel::setSlice(View::SliceBy sliceBy, View::Layers range, int layer, int sliceCount, std::string materialName) {
  std::lock_guard lock(mu_);
  const bool single = range != View::Layers::All;
  if (sliceBy == sliceBy_ && range == range_ && layer == layer_ && sliceCount == layerCount_ && single == single_ &&
      materialName == sliceMaterial_)
    return;
  sliceBy_ = sliceBy, range_ = range, layer_ = layer, layerCount_ = sliceCount, single_ = single;
  sliceMaterial_ = std::move(materialName);
  redrawLocked();
}

void MaterialsPanel::setState(bool hologram, bool easyPlace, bool mirror, bool locked) {
  std::lock_guard lock(mu_);
  if (hologram == hologram_ && easyPlace == easyPlace_ && mirror == mirror_ && locked == locked_) return;
  hologram_ = hologram, easyPlace_ = easyPlace, mirror_ = mirror, locked_ = locked;
  redrawLocked();
}

void MaterialsPanel::restyle() {
  std::lock_guard lock(mu_);
  redrawLocked();
}

void MaterialsPanel::setProgress(size_t built, size_t total) {
  std::lock_guard lock(mu_);
  if (built == built_ && total == total_) return;
  built_ = built, total_ = total;
  redrawLocked();
}

void MaterialsPanel::setVerify(const verify::Counts &counts, size_t total) {
  std::lock_guard lock(mu_);
  if (counts == counts_ && total == verifyTotal_) return;
  counts_ = counts, verifyTotal_ = total;
  redrawLocked();
}

void MaterialsPanel::setVerifyLines(const hologram::VerifySettings &lines) {
  std::lock_guard lock(mu_);
  lines_ = lines;
  redrawLocked();
}

void MaterialsPanel::setHudLayout(const HudLayout &layout) {
  std::lock_guard lock(mu_);
  hudLocked_ = layout.locked;
  panelScale_ = std::clamp(layout.panelScalePct, kHudScaleMin, kHudScaleMax) / 100.0f;
  badgeScale_ = std::clamp(layout.badgeScalePct, kHudScaleMin, kHudScaleMax) / 100.0f;
  if (layout.panelX >= 0.0f && layout.panelY >= 0.0f && std::isfinite(layout.panelX) && std::isfinite(layout.panelY)) {
    panelNormX_ = std::clamp(layout.panelX, 0.0f, 1.0f);
    panelNormY_ = std::clamp(layout.panelY, 0.0f, 1.0f);
    userMovedPanel_ = true;
  } else {
    panelNormX_ = panelNormY_ = -1.0f;
    px_ = py_ = -1.0f;
    userMovedPanel_ = false;
  }
  if (layout.badgeX >= 0.0f && layout.badgeY >= 0.0f && std::isfinite(layout.badgeX) && std::isfinite(layout.badgeY)) {
    badgeNormX_ = std::clamp(layout.badgeX, 0.0f, 1.0f);
    badgeNormY_ = std::clamp(layout.badgeY, 0.0f, 1.0f);
    userMovedButton_ = true;
  } else {
    badgeNormX_ = badgeNormY_ = -1.0f;
    bx_ = by_ = -1.0f;
    userMovedButton_ = false;
  }
  redrawLocked();
}

HudLayout MaterialsPanel::hudLayout() const {
  std::lock_guard lock(mu_);
  return {
      .locked = hudLocked_,
      .panelScalePct = static_cast<int>(std::lround(panelScale_ * 100.0f)),
      .badgeScalePct = static_cast<int>(std::lround(badgeScale_ * 100.0f)),
      .panelX = userMovedPanel_ ? panelNormX_ : -1.0f,
      .panelY = userMovedPanel_ ? panelNormY_ : -1.0f,
      .badgeX = userMovedButton_ ? badgeNormX_ : -1.0f,
      .badgeY = userMovedButton_ ? badgeNormY_ : -1.0f,
  };
}

std::array<float, 2> MaterialsPanel::currentPanelNorm() const {
  std::lock_guard lock(mu_);
  if (userMovedPanel_ && panelNormX_ >= 0.0f && panelNormY_ >= 0.0f) return {panelNormX_, panelNormY_};
  if (lastSw_ > 0.0f && lastSh_ > 0.0f && px_ >= 0.0f && py_ >= 0.0f)
    return {std::clamp(px_ / lastSw_, 0.0f, 1.0f), std::clamp(py_ / lastSh_, 0.0f, 1.0f)};
  return {0.21f, 0.12f};
}

std::array<float, 2> MaterialsPanel::currentBadgeNorm() const {
  std::lock_guard lock(mu_);
  if (userMovedButton_ && badgeNormX_ >= 0.0f && badgeNormY_ >= 0.0f) return {badgeNormX_, badgeNormY_};
  if (lastSw_ > 0.0f && lastSh_ > 0.0f && bx_ >= 0.0f && by_ >= 0.0f)
    return {std::clamp(bx_ / lastSw_, 0.0f, 1.0f), std::clamp(by_ / lastSh_, 0.0f, 1.0f)};
  return {0.15f, 0.12f};
}

bool MaterialsPanel::insideLocked(float x, float y) const {
  return visible_ && open_ && x >= x_ && x <= x_ + w_ && y >= y_ && y <= y_ + h_;
}

bool MaterialsPanel::onButtonLocked(float x, float y) const {
  return visible_ && x >= bx_ && x <= bx_ + bs_ && y >= by_ && y <= by_ + bs_;
}

bool MaterialsPanel::onTouch(const pl::input::TouchEvent &e) {
  std::string key, value;  // a tapped control, run once the lock is released
  {
    std::lock_guard lock(mu_);
    // Re-lay out if the HUD surface changed size since the last draw (startup 0x0 or orientation change).
    if (visible_) {
      const auto surface = mm::getHudSurfaceSize();
      if (surface.width > 0 && surface.height > 0 && (surface.width != lastSw_ || surface.height != lastSh_))
        redrawLocked();
    }
    const int action = e.action & 0xff;
    // Android ACTION_DOWN always starts a fresh gesture; clear any stale pointer left by an interrupted stream.
    if (action == kDown) {
      activePointer_ = -1;
      dragged_ = movingPanel_ = movingButton_ = false;
    }
    if (activePointer_ < 0) {
      // On menus the panel is not drawn, so it must not take taps (it swallowed the worlds list's "build test" row).
      // Without the world hook the panel is drawn everywhere, so it takes its taps everywhere too.
      if (hologram::installed() && !hologram::inWorld()) return false;
      const bool onButton = onButtonLocked(e.x, e.y);
      if ((action == kDown || action == kPointerDown) && (onButton || insideLocked(e.x, e.y))) {
        activePointer_ = e.pointerId;
        downX_ = lastX_ = e.x;
        downY_ = lastY_ = e.y;
        dragged_ = false;
        movingButton_ = onButton;
        movingPanel_ = !onButton && e.y < y_ + headerH_;  // the header drags the panel; its buttons still work as taps
        return true;
      }
      return false;
    }
    if (e.pointerId != activePointer_) return onButtonLocked(e.x, e.y) || insideLocked(e.x, e.y);

    const float slop = std::max(12.0f, row_ * 0.45f);
    if (action == kMove) {
      const bool canDrag = (!hudLocked_ && (movingButton_ || movingPanel_)) || (tab_ == Tab::Blocks && downY_ > listTop_);
      if (canDrag && std::hypot(e.x - downX_, e.y - downY_) > slop) dragged_ = true;
      if (dragged_ && movingButton_ && !hudLocked_) {
        bx_ += e.x - lastX_, by_ += e.y - lastY_;
        userMovedButton_ = true;
        redrawLocked();
      } else if (dragged_ && movingPanel_ && !hudLocked_) {
        px_ += e.x - lastX_, py_ += e.y - lastY_;
        userMovedPanel_ = true;
        redrawLocked();
      } else if (dragged_ && tab_ == Tab::Blocks && downY_ > listTop_) {
        scroll_ -= e.y - lastY_;
        redrawLocked();
      }
      lastX_ = e.x, lastY_ = e.y;
      return true;
    }
    if (action != kUp && action != kPointerUp && action != kCancel) return true;
    activePointer_ = -1;
    const bool wasDragged = dragged_;
    const bool wasMovingPanel = movingPanel_;
    const bool wasMovingButton = movingButton_;
    dragged_ = movingPanel_ = movingButton_ = false;
    if (wasDragged || action == kCancel) {
      if (wasDragged && !hudLocked_) {
        if (wasMovingPanel && panelNormX_ >= 0.0f && panelNormY_ >= 0.0f) {
          key = "hud_panel_pos";
          value = formatHudPos(panelNormX_, panelNormY_);
        } else if (wasMovingButton && badgeNormX_ >= 0.0f && badgeNormY_ >= 0.0f) {
          key = "hud_badge_pos";
          value = formatHudPos(badgeNormX_, badgeNormY_);
        }
      }
    } else if (wasMovingButton) {
      if (onButtonLocked(e.x, e.y) || std::hypot(e.x - downX_, e.y - downY_) <= slop) {
        open_ = !open_;
        sessionLog().write('I', open_ ? "Panel opened" : "Panel closed");
        if (!open_ && typing_) {
          typing_ = false;
          pl::input::hideKeyboard();
        }
        redrawLocked();
      }
      return true;
    } else {
      auto hitAt = [&](float tx, float ty) {
        for (const auto &c : controls_)
          if (tx >= c.x && tx <= c.x + c.w && ty >= c.y && ty <= c.y + c.h) key = c.key, value = c.value;
      };
      hitAt(e.x, e.y);
      if (key.empty() && std::hypot(e.x - downX_, e.y - downY_) <= slop) hitAt(downX_, downY_);
      if (!key.empty()) sessionLog().write('I', "Panel " + key + "=" + value);
      // Panel-only buttons start with '_' and never reach the mod.
      if (key == "_tab") {
        tab_ = value == "blocks" ? Tab::Blocks : Tab::Move;
        collapsed_ = false;
        redrawLocked();
        return true;
      }
      if (key == "_sub") {  // a row's ⋯
        subFor_ = value;
        search_.clear();
        results_.clear();
        scroll_ = 0;
        typing_ = true;
        pl::input::showKeyboard();
        redrawLocked();
        return true;
      }
      if (key == "_search") {
        typing_ = true;
        pl::input::showKeyboard();
        redrawLocked();
        return true;
      }
      if (key == "_pick" || key == "_held" || key == "_undo" || key == "_back") {
        const std::string from = subFor_;
        closeSubLocked();
        redrawLocked();
        if (key == "_back") return true;
        value = key == "_pick" ? from + ">" + value : from;
        key = key == "_pick" ? "substitute" : key == "_held" ? "sub_held" : "sub_undo";
      }
      if (key == "_hidedone") {
        hideDone_ = !hideDone_;
        scroll_ = 0;
        redrawLocked();
        return true;
      }
      if (key == "_menu") {  // the gear: LeviLauncher's mod menu, where the rest of BE-Matica's settings are
        mm::requestOpenMenu();
        return true;
      }
      if (key == "_collapse") {
        collapsed_ = !collapsed_;
        redrawLocked();
        return true;
      }
      if (key.empty() && tab_ == Tab::Blocks && subFor_.empty() && e.y > listTop_ && e.y < listBottom_) {
        const auto idx = static_cast<size_t>((e.y - listTop_ + scroll_) / itemH_);
        if (idx < rows_.size()) {
          const auto &name = materials_[rows_[idx]].name;
          sessionLog().write('I', "Panel toggle material " + name);
          if (!done_.erase(name)) done_.insert(name);
          redrawLocked();
        }
      }
    }
  }
  // The callback locks the mod, which calls back into this panel.
  if (!key.empty() && control_) control_(key, value);
  return true;
}

namespace {

// LeviLauncher's mod menu look: charcoal surfaces, rounded cards with a thin grey border, and mint green for
// whatever is on or selected (green text on a dark green fill).
constexpr uint32_t kPanel = 0xFF18191C, kBorder = 0xFF343A40, kButton = 0xFF24282C, kActiveFill = 0xFF25463B;
constexpr uint32_t kAccent = 0xFF4AE0A0, kWell = 0xFF151719, kStripe = 0x0AFFFFFF, kText = 0xFFE9ECEF, kDim = 0xFF8D949B;
constexpr uint32_t kShulker = 0xFFB18BC8;  // shulker-box purple
// With the game's skin the panel is its light grey, so text that sits straight on it is dark and unshadowed like the
// game's own; text on buttons and in wells is white with the game's grey and green.
constexpr uint32_t kInk = 0xFF404040, kInkGreen = 0xFF1C6B1C, kSkinDim = 0xFFAAAAAA, kSkinAccent = 0xFF55FF55;
constexpr uint32_t kSkinCount = 0xFFD0D0D0;  // counts under the names: brighter than kSkinDim to read on the stripes

void rect(std::vector<mm::DrawCommand> &cmds, float x, float y, float w, float h, uint32_t color) {
  mm::DrawCommand cmd;
  cmd.type = mm::DrawCommandType::RectFilled;
  cmd.x = x; cmd.y = y; cmd.w = w; cmd.h = h; cmd.color = color;
  cmds.push_back(std::move(cmd));
}

// The overlay has no rounded rectangle, so each corner is built from four slices of a quarter circle.
void roundRect(std::vector<mm::DrawCommand> &cmds, float x, float y, float w, float h, float r, uint32_t color) {
  if (skin::available()) return rect(cmds, x, y, w, h, color);  // square corners, like the game's
  r = std::min({r, w / 2, h / 2});
  constexpr int kSlices = 4;
  const float step = r / kSlices;
  for (int i = 0; i < kSlices; ++i) {
    const float dy = r - (i + 0.5f) * step, d = r - std::sqrt(std::max(0.0f, r * r - dy * dy));
    rect(cmds, x + d, y + i * step, w - 2 * d, step, color);
    rect(cmds, x + d, y + h - (i + 1) * step, w - 2 * d, step, color);
  }
  rect(cmds, x, y + r, w, h - 2 * r, color);
}

// A rounded card: a border-coloured shape with the fill inset by `e`.
void card(std::vector<mm::DrawCommand> &cmds, float x, float y, float w, float h, float r, float e, uint32_t fill,
          uint32_t border) {
  roundRect(cmds, x, y, w, h, r, border);
  roundRect(cmds, x + e, y + e, w - 2 * e, h - 2 * e, r - e, fill);
}

// The pixel font sheet only covers ASCII plus a handful of mapped symbols; accented Latin and CJK fall back to the
// launcher's native UTF-8 text renderer so Spanish, Portuguese and Simplified Chinese never turn into '?'.
bool canUseSkinFont(std::string_view s) {
  for (size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    uint32_t cp = n == 1 ? c : c & (0xFF >> (n + 1));
    for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += n;
    const bool ok = (cp >= 0x20 && cp <= 0x7E) || cp == 0xB0 || cp == 0x2013 || cp == 0x2014 || cp == 0x2026 ||
                    cp == 0x2192 || cp == 0x2713;
    if (!ok) return false;
  }
  return true;
}

// `y` is the top of a line `size` tall; the launcher places text by its baseline, so it is moved down to it.
void text(std::vector<mm::DrawCommand> &cmds, float x, float y, float size, uint32_t color, std::string s) {
  if (skin::available() && canUseSkinFont(s)) {
    const int scale = skin::textScale(size);
    return skin::drawText(cmds, x, y + (size - skin::lineHeight(scale)) / 2, scale, color, s, color != kInk && color != kInkGreen);
  }
  mm::DrawCommand cmd;
  cmd.type = mm::DrawCommandType::Text;
  cmd.x = x; cmd.y = y + size * 0.85f; cmd.color = color; cmd.size = size; cmd.text = std::move(s);
  cmds.push_back(std::move(cmd));
}

// Rough width of a label; multi-byte UTF-8 characters count once (full-width CJK = 1.0 em).
// The launcher's font is proportional, so labels are centred with rough per-character advances (in ems,
// measured from on-screen labels).
float textWidth(const std::string &s, float font) {
  if (skin::available() && canUseSkinFont(s)) return skin::textWidth(s, skin::textScale(font));
  float em = 0;
  for (size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    uint32_t cp = n == 1 ? c : c & (0xFF >> (n + 1));
    for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += n;
    if (cp < 0x80) {
      if (std::strchr("ijl|.,:;!'", static_cast<char>(cp))) em += 0.25f;
      else if (cp == ' ') em += 0.25f;
      else if (std::strchr("ftrI", static_cast<char>(cp))) em += 0.34f;
      else if (std::strchr("mwMW", static_cast<char>(cp))) em += 0.85f;
      else if (cp >= 'A' && cp <= 'Z') em += 0.65f;
      else em += 0.53f;
    } else if (cp >= 0x2E80) {
      em += 1.0f;
    } else if (cp >= 0x00C0 && cp <= 0x024F) {
      em += 0.55f;
    } else {
      em += 0.4f;  // the symbols used here (degree sign, arrows) are narrow
    }
  }
  return font * em;
}

// `s` cut to fit `maxW`, ending in an ellipsis when cut.
std::string fitText(std::string s, float font, float maxW) {
  if (textWidth(s, font) <= maxW) return s;
  while (!s.empty() && textWidth(s + "\xE2\x80\xA6", font) > maxW) {
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
  }
  return s + "\xE2\x80\xA6";
}

using icons::Icon;

// The game's panel, button or well in place of a flat card, when its skin is loaded.
bool skinBox(std::vector<mm::DrawCommand> &cmds, skin::Box kind, float x, float y, float w, float h, float font) {
  return skin::available() && skin::drawBox(cmds, kind, x, y, w, h, skin::boxScale(skin::textScale(font)));
}

// A Lucide icon centred in an s x s square at (x, y), drawn at 60% of the square.
void icon(std::vector<mm::DrawCommand> &cmds, Icon which, float x, float y, float s, uint32_t color = kText) {
  const float px = std::round(s * 0.6f);
  const std::string id = icons::image(which, static_cast<int>(px), color);
  if (id.empty()) return;
  mm::DrawCommand cmd;
  cmd.type = mm::DrawCommandType::Image;
  cmd.x = std::round(x + (s - px) / 2); cmd.y = std::round(y + (s - px) / 2);
  cmd.w = px; cmd.h = px; cmd.color = 0xFFFFFFFF; cmd.imageId = id;
  cmds.push_back(std::move(cmd));
}

}  // namespace

static std::array<std::atomic<float>, 4> gPanelRect{};
std::array<float, 4> panelRect() { return {gPanelRect[0], gPanelRect[1], gPanelRect[2], gPanelRect[3]}; }

void MaterialsPanel::redrawLocked() {
  std::vector<mm::DrawCommand> cmds;
  controls_.clear();
  const auto surface = mm::getHudSurfaceSize();
  const float sh = surface.height > 0 ? surface.height : 1080, sw = surface.width > 0 ? surface.width : 2400;
  lastSw_ = surface.width > 0 ? surface.width : sw;
  lastSh_ = surface.height > 0 ? surface.height : sh;
  if (visible_) {
    const bool sk = skin::available(), light = sk && !skin::oreUi();  // light: the grey Minecraft panel
    const uint32_t accent = sk ? kSkinAccent : kAccent, dim = sk ? kSkinDim : kDim;  // on buttons and in wells
    const uint32_t ink = light ? kInk : sk ? kSkinDim : kDim, inkText = light ? kInk : kText,
                   inkOn = light ? kInkGreen : sk ? kSkinAccent : kAccent;  // on the panel
    const uint32_t iconOn = sk && !light ? kText : accent;  // green on Ore UI's green active button would vanish
    const float baseFont = sh * 0.032f;
    const float font = baseFont * panelScale_, pad = font * 0.5f, ctrlH = font * 2.3f;
    row_ = font * 1.55f;
    headerH_ = font * 2.4f;
    w_ = std::min(sw * 0.94f, font * (sk ? 22 : 17));  // the pixel font is wider; never exceed the screen
    if (dragged_ && movingPanel_) {
      // Keep px_/py_ as updated by the active drag gesture.
    } else if (!userMovedPanel_ || panelNormX_ < 0.0f || panelNormY_ < 0.0f) {
      px_ = sw * 0.21f;
      py_ = sh * 0.12f;  // right of the launcher's own buttons at the top left
    } else {
      px_ = panelNormX_ * sw;
      py_ = panelNormY_ * sh;
    }
    px_ = std::clamp(px_, 0.0f, std::max(0.0f, sw - w_));
    py_ = std::clamp(py_, 0.0f, std::max(0.0f, sh - headerH_));
    if (dragged_ && movingPanel_ && sw > 0.0f && sh > 0.0f) {
      panelNormX_ = px_ / sw;
      panelNormY_ = py_ / sh;
    }
    x_ = px_, y_ = py_;
    const float radius = font * 0.45f, edge = std::max(1.0f, std::round(font * 0.06f));

    auto button = [&](float bx, float by, float bw, float bh, const std::string &label, std::string key,
                      std::string value, bool active) {
      if (!skinBox(cmds, active ? skin::Box::ButtonOn : skin::Box::Button, bx, by, bw, bh, font))
        card(cmds, bx, by, bw, bh, radius, edge, active ? kActiveFill : kButton, active ? kActiveFill : kBorder);
      if (!label.empty()) {
        const std::string fitted = fitText(label, font, std::max(0.0f, bw - pad));
        text(cmds, bx + (bw - textWidth(fitted, font)) / 2, by + (bh - font) / 2, font, active && !sk ? kAccent : kText, fitted);
      }
      controls_.push_back({bx, by, bw, bh, std::move(key), std::move(value)});
    };

    // Body first, so the header is drawn over it.
    float bodyH = 0;
    if (!collapsed_) {
      const float top = y_ + headerH_ + pad, half = (w_ - pad * 3) / 2;
      float yy = top;
      if (tab_ == Tab::Move) {
        // D-pad moves along the player's view (up = forward, left = their left); the column on the right moves along Y.
        const float gap = pad * 0.5f;
        const std::string hereLabel = i18n::tr("Here");
        const float wantC = std::max(ctrlH * 1.15f, textWidth(hereLabel, font) + pad * 1.6f);
        const float c = std::min(wantC, (w_ - pad * 2 - gap * 2 - pad * 1.5f) / 4);
        const float split = std::min(pad * 4, std::max(pad * 1.5f, w_ - pad * 2 - c * 4 - gap * 2));
        const float dx = x_ + (w_ - (c * 4 + gap * 2 + split)) / 2;
        auto arrow = [&](float bx, float by, Icon which, const char *key) {
          button(bx, by, c, c, "", key, "", false);
          icon(cmds, which, bx, by, c);
        };
        arrow(dx + c + gap, yy, Icon::ArrowUp, "forward");
        arrow(dx, yy + c + gap, Icon::ArrowLeft, "left");
        button(dx + c + gap, yy + c + gap, c, c, hereLabel, "move", "", false);  // brings the hologram to the player
        arrow(dx + (c + gap) * 2, yy + c + gap, Icon::ArrowRight, "right");
        arrow(dx + c + gap, yy + (c + gap) * 2, Icon::ArrowDown, "back");
        const float yx = dx + (c + gap) * 2 + c + split;
        arrow(yx, yy, Icon::ArrowUp, "up");
        // The Y column's label sits in a well between its arrows, so it reads as part of the column.
        const float ly = yy + c + gap;
        if (!skinBox(cmds, skin::Box::Well, yx, ly, c, c, font)) roundRect(cmds, yx, ly, c, c, radius, kWell);
        text(cmds, yx + (c - textWidth("Y", font)) / 2, ly + (c - font) / 2, font, kText, "Y");
        arrow(yx, yy + (c + gap) * 2, Icon::ArrowDown, "down");
        yy += (c + gap) * 3 + pad;
        button(x_ + pad, yy, half, ctrlH, i18n::tr("Rotate +90\xC2\xB0"), "rotate", "", false);
        button(x_ + pad * 2 + half, yy, half, ctrlH, i18n::tr("Mirror"), "mirror", "", mirror_);
        yy += ctrlH + pad * 2;

        const float unit = (w_ - pad * 5) / 6;  // arrow, label (3 units), arrow, All
        const std::string totalStr = std::to_string(layerCount_), curStr = std::to_string(layer_ + 1);
        std::string layerText;
        if (layerCount_ == 0) {
          layerText = i18n::tr("No layers");
        } else if (range_ == View::Layers::All) {
          layerText = sliceBy_ == View::SliceBy::X          ? "All " + totalStr + " X"
                      : sliceBy_ == View::SliceBy::Z        ? "All " + totalStr + " Z"
                      : sliceBy_ == View::SliceBy::Material ? "All " + totalStr + " mats"
                                                            : i18n::fmt("All {0} layers", totalStr);
        } else if (sliceBy_ == View::SliceBy::Material) {
          const std::string mat = sliceMaterial_.empty() ? "Mat" : displayName(sliceMaterial_);
          layerText = range_ == View::Layers::UpTo   ? "1-" + curStr + "/" + totalStr + " " + mat
                      : range_ == View::Layers::From ? curStr + "-" + totalStr + " " + mat
                                                     : curStr + "/" + totalStr + " " + mat;
        } else {
          const char *ax = sliceBy_ == View::SliceBy::X ? "X" : sliceBy_ == View::SliceBy::Z ? "Z" : "Y";
          layerText = range_ == View::Layers::UpTo
                          ? std::string(ax) + " 1-" + curStr + "/" + totalStr
                          : range_ == View::Layers::From
                                ? std::string(ax) + " " + curStr + "-" + totalStr + "/" + totalStr
                                : sliceBy_ == View::SliceBy::Y ? i18n::fmt("Layer {0}/{1}", curStr, totalStr)
                                      : std::string(ax) + " " + curStr + "/" + totalStr;
        }
        const std::string fittedLayer = fitText(layerText, font, std::max(0.0f, unit * 3));
        button(x_ + pad, yy, unit, ctrlH, "<", "layer_down", "", false);
        text(cmds, x_ + pad * 2 + unit + (unit * 3 - textWidth(fittedLayer, font)) / 2, yy + (ctrlH - font) / 2, font,
             inkText, fittedLayer);
        button(x_ + pad * 3 + unit * 4, yy, unit, ctrlH, ">", "layer_up", "", false);
        button(x_ + pad * 4 + unit * 5, yy, unit, ctrlH, i18n::tr("All"), "layers", "all", !single_);
        yy += ctrlH + pad * 0.8f;

        const float modeH = ctrlH * 0.85f;
        const char *byLabel = sliceBy_ == View::SliceBy::X          ? "By: X"
                              : sliceBy_ == View::SliceBy::Z        ? "By: Z"
                              : sliceBy_ == View::SliceBy::Material ? "By: Mat"
                                                                    : "By: Y";
        const char *byNext = sliceBy_ == View::SliceBy::Y          ? "x"
                             : sliceBy_ == View::SliceBy::X        ? "z"
                             : sliceBy_ == View::SliceBy::Z        ? "material"
                                                                   : "y";
        const char *rangeLabel = range_ == View::Layers::Single ? "Show: One"
                                 : range_ == View::Layers::UpTo ? "Show: Up to"
                                 : range_ == View::Layers::From ? "Show: From"
                                                                : "Show: All";
        const char *rangeNext = range_ == View::Layers::All      ? "single"
                                : range_ == View::Layers::Single ? "upto"
                                : range_ == View::Layers::UpTo   ? "from"
                                                                 : "all";
        button(x_ + pad, yy, half, modeH, byLabel, "slice_by", byNext, sliceBy_ != View::SliceBy::Y);
        button(x_ + pad * 2 + half, yy, half, modeH, rangeLabel, "layers", rangeNext, range_ != View::Layers::All);
        yy += modeH + pad * 1.5f;

        button(x_ + pad, yy, half, ctrlH, i18n::tr("Hologram"), "hologram", hologram_ ? "0" : "1", hologram_);
        button(x_ + pad * 2 + half, yy, half, ctrlH, i18n::tr("Easy Place"), "easyplace", easyPlace_ ? "0" : "1", easyPlace_);
        yy += ctrlH + pad * 2;

        // Build verifier lines: label left, count right, in the marker's colour.
        struct Line {
          bool show;
          bool isProgress;
          const char *label;
          size_t n;
          uint32_t color;
        };
        const bool vOn = lines_.on && verifyTotal_ > 0;
        const Line verifyLines[] = {{vOn && lines_.progressLine, true, i18n::tr("Progress"), counts_.correct, inkOn},
                                    {vOn && lines_.wrongBlock, false, i18n::tr("Wrong block"), counts_.wrongType, light ? 0xFFAA0000 : 0xFFFF6B6B},
                                    {vOn && lines_.wrongOrientation, false, i18n::tr("Wrong orientation"), counts_.wrongState, light ? 0xFF806000 : 0xFFFFE066},
                                    {vOn && lines_.extra, false, i18n::tr("Extra"), counts_.extra, light ? 0xFF8A008A : 0xFFFF66E6}};
        for (const Line &l : verifyLines) {
          if (!l.show) continue;
          const std::string value = l.isProgress ? std::to_string(l.n) + " / " + std::to_string(verifyTotal_) : std::to_string(l.n);
          text(cmds, x_ + pad * 2, yy + (row_ - font) / 2, font, l.n || l.isProgress ? l.color : ink, l.label);
          text(cmds, x_ + w_ - pad * 2 - textWidth(value, font), yy + (row_ - font) / 2, font, l.n || l.isProgress ? l.color : ink, value);
          yy += row_;
        }
      } else if (!subFor_.empty()) {
        // Substitute view: what is replaced, the search box, matching blocks, then Held block / Undo / Back.
        size_t count = 0;
        bool substituted = false;
        for (const auto &m : materials_)
          if (m.name == subFor_) count = m.count, substituted = !m.was.empty();
        text(cmds, x_ + pad * 2, yy + (row_ - font) / 2, font, ink,
             fitText(i18n::fmt("Replace {0} ({1})", displayName(subFor_), std::to_string(count)), font, w_ - pad * 4));
        yy += row_ + pad;
        const float boxX = x_ + pad, boxW = w_ - pad * 2;
        if (!skinBox(cmds, skin::Box::Well, boxX, yy, boxW, ctrlH, font))
          card(cmds, boxX, yy, boxW, ctrlH, radius, edge, kWell, typing_ ? kAccent : kBorder);
        controls_.push_back({boxX, yy, boxW, ctrlH, "_search", ""});
        const std::string shown = search_.empty() && !typing_ ? std::string(i18n::tr("Search blocks...")) : search_ + (typing_ ? "_" : "");
        text(cmds, boxX + font * 0.6f, yy + (ctrlH - font) / 2, font, search_.empty() && !typing_ ? dim : kText,
             fitText(shown, font, std::max(0.0f, boxW - font * 1.2f)));
        yy += ctrlH + pad;
        listTop_ = yy;
        listBottom_ = listTop_ + row_ * 5;
        const float wellX = x_ + pad, wellW = w_ - pad * 2;
        if (!skinBox(cmds, skin::Box::Well, wellX, listTop_, wellW, listBottom_ - listTop_, font))
          roundRect(cmds, wellX, listTop_, wellW, listBottom_ - listTop_, radius, kWell);
        if (results_.empty()) {
          text(cmds, wellX + font * 0.5f, listTop_ + (row_ - font) / 2, font, dim,
               fitText(search_.empty() ? i18n::tr("Type a block name") : i18n::tr("No block matches"), font, wellW - font));
        }
        const float contentH = row_ * results_.size();
        const float maxScroll = std::max(0.0f, contentH - (listBottom_ - listTop_));
        scroll_ = std::clamp(scroll_, 0.0f, maxScroll);
        for (size_t k = static_cast<size_t>(scroll_ / row_); k < results_.size(); ++k) {
          const float ry = listTop_ + k * row_ - scroll_;
          if (ry + row_ > listBottom_) break;
          if (k % 2) rect(cmds, wellX, ry, wellW, row_, kStripe);
          text(cmds, wellX + font * 0.5f, ry + (row_ - font) / 2, font, kText, fitText(displayName(results_[k]), font, wellW - font * 1.5f));
          controls_.push_back({wellX, ry, wellW, row_, "_pick", results_[k]});
        }
        yy = listBottom_ + pad;
        const int n = substituted ? 3 : 2;
        const float bw = (w_ - pad * (n + 1)) / n;
        float bx = x_ + pad;
        button(bx, yy, bw, ctrlH, i18n::tr("Held block"), "_held", "", false);
        bx += bw + pad;
        if (substituted) {
          button(bx, yy, bw, ctrlH, i18n::tr("Undo"), "_undo", "", false);
          bx += bw + pad;
        }
        button(bx, yy, bw, ctrlH, i18n::tr("Back"), "_back", "", false);
        yy += ctrlH + pad;
      } else {
        const std::string title = title_.empty() ? std::string(i18n::tr("No structure loaded"))
                                                 : title_ + "   " + std::to_string(done_.size()) + "/" +
                                                       std::to_string(materials_.size());
        text(cmds, x_ + pad * 2, yy + (row_ - font) / 2, font, ink, fitText(title, font, std::max(0.0f, w_ - pad * 4)));
        yy += row_ + pad;
        button(x_ + pad, yy, half, ctrlH, i18n::tr("Hide done"), "_hidedone", "", hideDone_);
        button(x_ + pad * 2 + half, yy, half, ctrlH, scopeVisible_ ? i18n::tr("Shown layers") : i18n::tr("Whole build"), "scope",
               scopeVisible_ ? "all" : "visible", scopeVisible_);
        yy += ctrlH + pad;
        rows_.clear();
        for (size_t k = 0; k < materials_.size(); ++k)
          if (!hideDone_ || materials_[k].missing > 0) rows_.push_back(k);
        listTop_ = yy;
        itemH_ = font * 3.9f;  // name, needed, missing / in inventory
        listBottom_ = listTop_ + itemH_ * 3;
        const float wellX = x_ + pad, wellW = w_ - pad * 2;
        if (!skinBox(cmds, skin::Box::Well, wellX, listTop_, wellW, listBottom_ - listTop_, font))
          roundRect(cmds, wellX, listTop_, wellW, listBottom_ - listTop_, radius, kWell);

        const float contentH = itemH_ * rows_.size();
        const float maxScroll = std::max(0.0f, contentH - (listBottom_ - listTop_));
        scroll_ = std::clamp(scroll_, 0.0f, maxScroll);
        // Each row: the name on top (full width), the count under it, the ⋯ button at the right, then the scrollbar.
        const float dotsW = row_ * 1.1f, dotsX = wellX + wellW - font * 0.7f - dotsW;
        const float nameX = wellX + font * 0.5f, line = font * 1.2f, lineTop = (itemH_ - line * 2 - font) / 2;
        for (size_t r = static_cast<size_t>(scroll_ / itemH_); r < rows_.size(); ++r) {
          const size_t k = rows_[r];
          const float ry = listTop_ + r * itemH_ - scroll_;
          if (ry + itemH_ > listBottom_ + 0.5f) break;
          const bool done = done_.count(materials_[k].name) > 0;
          if (k % 2) rect(cmds, wellX, ry, wellW, itemH_, kStripe);
          // A ticked row is green; a substituted block is marked with *, and its ⋯ view offers Undo.
          text(cmds, nameX, ry + lineTop, font, done ? accent : kText,
               fitText((done ? "\xE2\x9C\x93 " : "") + displayName(materials_[k].name) + (materials_[k].was.empty() ? "" : " *"),
                       font, dotsX - nameX - font * 0.3f));
          // "5134 = 2 [shulker] + 26s + 14": full shulker boxes, full stacks, then loose blocks.
          const float rowMaxW = std::max(0.0f, dotsX - nameX - font * 0.3f);
          const size_t n = materials_[k].count;
          const int stack = itemmap::stackSize(materials_[k].name);
          const itemmap::Breakdown b = itemmap::breakdown(n, stack);
          auto formatBreakdown = [&](bool compact) {
            std::string h = std::to_string(n), t;
            if ((stack > 1 && n >= static_cast<size_t>(stack)) || b.shulkers) {
              const char *eq = compact ? "=" : " = ";
              const char *plus = compact ? "+" : " + ";
              h += eq;
              if (b.shulkers) h += std::to_string(b.shulkers);
              if (b.stacks) t += (b.shulkers ? plus : "") + std::to_string(b.stacks) + "s";
              if (b.rest) t += (b.shulkers || b.stacks ? plus : "") + std::to_string(b.rest);
            }
            return std::pair<std::string, std::string>(std::move(h), std::move(t));
          };
          auto [head, tail] = formatBreakdown(false);
          float boxW = b.shulkers ? font * 1.2f : 0;
          if (textWidth(head, font) + boxW + textWidth(tail, font) > rowMaxW) {
            std::tie(head, tail) = formatBreakdown(true);
          }
          const float cy = ry + lineTop + line;
          const uint32_t countColor = done ? accent : sk ? kSkinCount : kDim;
          if (b.shulkers && textWidth(head, font) + boxW > rowMaxW) {
            boxW = 0;
            head = fitText(std::to_string(n), font, rowMaxW);
            tail.clear();
          } else if (textWidth(head, font) + boxW + textWidth(tail, font) > rowMaxW) {
            const float rem = std::max(0.0f, rowMaxW - textWidth(head, font) - boxW);
            tail = rem > textWidth("...", font) ? fitText(tail, font, rem) : std::string();
          }
          text(cmds, nameX, cy, font, countColor, head);
          if (boxW > 0) icon(cmds, Icon::Box, nameX + textWidth(head, font), cy + (font - boxW) / 2, boxW, kShulker);
          if (!tail.empty()) text(cmds, nameX + textWidth(head, font) + boxW, cy, font, countColor, tail);
          // Third line: what is still to place, and what the inventory holds against it.
          const Material &m = materials_[k];
          const float ly = cy + line;
          std::string missing = m.missing ? i18n::fmt("Missing {0}", std::to_string(m.missing)) : std::string(i18n::tr("Done"));
          std::string have = m.haveKnown ? i18n::fmt("Have {0}", std::to_string(m.have)) : std::string(i18n::tr("Have ?"));
          float gapMH = font;
          if (textWidth(missing, font) + gapMH + textWidth(have, font) > rowMaxW) {
            gapMH = font * 0.5f;
            if (m.missing && textWidth(missing, font) + gapMH + textWidth(have, font) > rowMaxW)
              missing = i18n::fmt("Miss {0}", std::to_string(m.missing));
          }
          const float missW = textWidth(missing, font);
          text(cmds, nameX, ly, font, m.missing ? countColor : accent, fitText(missing, font, rowMaxW));
          if (missW + gapMH < rowMaxW) {
            text(cmds, nameX + missW + gapMH, ly, font, m.haveKnown && m.have >= m.missing ? accent : countColor,
                 fitText(have, font, rowMaxW - missW - gapMH));
          }
          icon(cmds, Icon::Ellipsis, dotsX + (dotsW - row_) / 2, ry + (itemH_ - row_) / 2, row_, dim);
          controls_.push_back({dotsX, ry, dotsW, itemH_, "_sub", materials_[k].name});
        }
        if (rows_.empty())
          text(cmds, nameX, listTop_ + (row_ - font) / 2, font, dim,
               fitText(materials_.empty() ? i18n::tr("No structure loaded") : i18n::tr("Everything is built"), font, wellW - font));
        if (maxScroll > 0) {
          const float trackH = listBottom_ - listTop_, barH = std::max(row_, trackH * trackH / contentH);
          roundRect(cmds, wellX + wellW - font * 0.45f, listTop_ + (trackH - barH) * (scroll_ / maxScroll), font * 0.3f,
                    barH, font * 0.15f, sk ? 0xFF8B8B8B : kBorder);
        }
        yy = listBottom_ + pad;
      }
      bodyH = yy - (y_ + headerH_);
    }
    h_ = headerH_ + bodyH;
    // The background's height is only known now, so it goes in under the body.
    std::vector<mm::DrawCommand> bg;
    if (!skinBox(bg, skin::Box::Panel, x_, y_, w_, h_, font)) card(bg, x_, y_, w_, h_, font * 0.8f, edge, kPanel, kBorder);
    cmds.insert(cmds.begin(), bg.begin(), bg.end());

    // Header: progress, then lock, Blocks / Move tabs and collapse at the right, over a divider.
    if (!collapsed_) rect(cmds, x_ + edge, y_ + headerH_, w_ - 2 * edge, edge, sk ? 0xFF8B8B8B : kBorder);
    const std::string progress =
        total_ == 0 ? "--" : i18n::fmt("{0}% built", std::to_string(static_cast<int>(built_ * 100 / total_)));
    const float dot = std::max(2.0f, std::round(font * 0.14f));  // 2x3 grip dots: hidden while HUD layout is locked
    if (!hudLocked_) {
      for (int c = 0; c < 2; ++c)
        for (int r = -1; r <= 1; ++r)
          rect(cmds, x_ + pad * 1.5f + c * dot * 2.5f, y_ + headerH_ / 2 + r * dot * 2.5f - dot / 2, dot, dot, ink);
    }
    const float s = headerH_ - pad * 2;
    const float progressX = hudLocked_ ? x_ + pad * 1.5f : x_ + pad * 2.5f + dot * 4;
    const float gearX = x_ + w_ - pad - s - (s + pad) * 4;
    text(cmds, progressX, y_ + (headerH_ - font) / 2, font, total_ ? inkOn : ink,
         fitText(progress, font, std::max(0.0f, gearX - progressX - pad)));
    float bx = x_ + w_ - pad - s;
    button(bx, y_ + pad, s, s, "", "_collapse", "", false);
    icon(cmds, collapsed_ ? Icon::ChevronDown : Icon::ChevronUp, bx, y_ + pad, s, dim);
    bx -= s + pad;
    button(bx, y_ + pad, s, s, "", "_tab", "move", !collapsed_ && tab_ == Tab::Move);
    icon(cmds, Icon::Move, bx, y_ + pad, s, !collapsed_ && tab_ == Tab::Move ? iconOn : dim);
    bx -= s + pad;
    button(bx, y_ + pad, s, s, "", "_tab", "blocks", !collapsed_ && tab_ == Tab::Blocks);
    icon(cmds, Icon::List, bx, y_ + pad, s, !collapsed_ && tab_ == Tab::Blocks ? iconOn : dim);
    bx -= s + pad;
    button(bx, y_ + pad, s, s, "", "lock", locked_ ? "0" : "1", locked_);
    icon(cmds, locked_ ? Icon::Lock : Icon::LockOpen, bx, y_ + pad, s, locked_ ? iconOn : dim);
    bx -= s + pad;
    button(bx, y_ + pad, s, s, "", "_menu", "", false);
    icon(cmds, Icon::Settings, bx, y_ + pad, s, dim);
    // Closed: the panel is laid out (so it reopens where it was) but nothing of it is drawn or tappable.
    if (!open_) {
      cmds.clear();
      controls_.clear();
    }

    // The cube button, drawn last so it stays on top.
    const float baseHeaderH = baseFont * 2.4f;
    bs_ = std::clamp(std::round(baseHeaderH * 1.05f * badgeScale_), 24.0f, std::min(sw, sh) * 0.45f);
    if (dragged_ && movingButton_) {
      // Keep bx_/by_ as updated by the active drag gesture.
    } else if (!userMovedButton_ || badgeNormX_ < 0.0f || badgeNormY_ < 0.0f) {
      bx_ = px_ - bs_ - pad * 2;
      by_ = py_;
    } else {
      bx_ = badgeNormX_ * sw;
      by_ = badgeNormY_ * sh;
    }
    bx_ = std::clamp(bx_, 0.0f, std::max(0.0f, sw - bs_));
    by_ = std::clamp(by_, 0.0f, std::max(0.0f, sh - bs_));
    if (dragged_ && movingButton_ && sw > 0.0f && sh > 0.0f) {
      badgeNormX_ = bx_ / sw;
      badgeNormY_ = by_ / sh;
    }
    // A smooth circle: slightly see-through charcoal, mint ring and cube while the panel is open.
    const std::string badge = icons::badge(Icon::Box, static_cast<int>(bs_), 0xE618191C, open_ ? kAccent : kBorder,
                                           open_ ? kAccent : kText);
    if (!badge.empty()) {
      mm::DrawCommand cmd;
      cmd.type = mm::DrawCommandType::Image;
      cmd.x = std::round(bx_); cmd.y = std::round(by_); cmd.w = bs_; cmd.h = bs_;
      cmd.color = 0xFFFFFFFF; cmd.imageId = badge;
      cmds.push_back(std::move(cmd));
    }
  }
  const bool shown = visible_ && open_;
  const float area[4] = {x_, y_, w_, h_};
  for (int k = 0; k < 4; ++k) gPanelRect[k] = shown ? area[k] : 0;
  // The toast goes last so it is never hidden under the panel.
  if (!toast_.empty()) {
    const float font = sh * 0.04f;
    const float maxToastW = sw * 0.92f;
    const std::string shown = fitText(toast_, font, std::max(0.0f, maxToastW - font * 1.6f));
    const float w = std::min(maxToastW, textWidth(shown, font) + font * 1.6f), h = font * 1.9f;
    const float x = (sw - w) / 2, y = sh * 0.18f;
    if (!skinBox(cmds, skin::Box::Button, x, y, w, h, font))
      card(cmds, x, y, w, h, font * 0.6f, std::max(1.0f, std::round(font * 0.06f)), kPanel, kBorder);
    text(cmds, x + font * 0.8f, y + (h - font) / 2, font, kText, shown);
  }
  mm::submitDrawCommands(moduleId_, cmds);
}

}  // namespace bematica
