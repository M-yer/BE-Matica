#include "blockmap.hpp"
#include "capture.hpp"
#include "easyplace.hpp"
#include "help_text.hpp"
#include "hologram.hpp"
#include "textured.hpp"
#include "library.hpp"
#include "session_log.hpp"
#include "litematic.hpp"
#include "materials_panel.hpp"
#include "mapart.hpp"
#include "oreui.hpp"
#include "skin.hpp"
#include "waila.hpp"
#include "zipfile.hpp"

#include <pl/Input.hpp>
#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>
#include <pl/ModMenuConfig.hpp>

#include <nlohmann/json.hpp>
#include <sys/system_properties.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_set>
#include <vector>

#define BEMATICA_GAME "1.26.70"  // keep in step with game.hpp

namespace bematica {

namespace fs = std::filesystem;
namespace mm = pl::modmenu;

constexpr const char *kModule = "bematica.main";
// Its own module so the control panel can be switched on and off in the launcher.
constexpr const char *kControlsModule = "bematica.controls";
constexpr const char *kLookModule = "bematica.lookat";

// The launcher app can always read its own folder on shared storage; Download needs "All files access".
fs::path appStorageDir() {
  std::string pkg;
  std::getline(std::ifstream("/proc/self/cmdline"), pkg, '\0');
  pkg = pkg.substr(0, pkg.find(':'));
  return fs::path("/sdcard/Android/data") / pkg / "files";
}

std::string sizeText(const Structure &s) {
  return std::to_string(s.size[0]) + " x " + std::to_string(s.size[1]) + " x " + std::to_string(s.size[2]);
}

class Mod {
public:
  static Mod &instance() {
    static Mod mod;
    return mod;
  }

  ~Mod() {
    stopMaterialWorker();
    if (mapArtWorker_.joinable()) mapArtWorker_.join();
  }

  bool load(pl::mod::ModContext &ctx) {
    auto property = [](const char *name) {
      char value[PROP_VALUE_MAX]{};
      return std::string(__system_property_get(name, value) ? value : "unknown");
    };
    const auto mc = gameVersion();
    const auto dir = ctx.modRootPath().empty() ? appStorageDir() / "BE-Matica" : ctx.dataDir();
    sessionLog().open(dir / "bematica.log",
                      "BE-Matica " + ctx.info().version + "\nMinecraft: " + (mc.empty() ? "unknown (target " BEMATICA_GAME ")" : mc) +
                      "\nModel: " + property("ro.product.model") + "\nAndroid: " + property("ro.build.version.release"));
    logMessage(ctx.logger(), 'I', "BE-Matica {} loaded (built {} {})", ctx.info().version, __DATE__, __TIME__);
    return true;
  }

  bool enable(pl::mod::ModContext &ctx) {
    ctx_ = &ctx;
    mapArtClosing_ = false;
    startMaterialWorker();
    structuresDir_ = appStorageDir() / "BE-Matica" / "structures";
    std::error_code ec;
    fs::create_directories(structuresDir_, ec);
    logInfo("BE-Matica " + ctx.info().version + " enabled (built " __DATE__ " " __TIME__ ", target MC " BEMATICA_GAME ")");
    loadLauncherConfig(ctx.configDir() / "config.json");

    bool ok = mm::ModuleBuilder(kModule, "BE-Matica")
                  .description("Load a structure and see the blocks it needs.")
                  .modId(ctx.id())
                  .defaultEnabled(true)
                  .hideInHudEditor(false)
                  .onToggle([this](std::string_view, bool on) {
                    std::lock_guard lock(mu_);
                    enabled_ = on;
                    hologram::setVisible(enabled_ && hologramOn_);
                    applyLookLocked();
                    syncPanelLocked();
                  })
                  .onConfigChanged([this](std::string_view, std::string_view key, std::string_view value) {
                    onSetting(key, value);
                  })
                  .registerModule();
    if (!ok) logMessage(ctx.logger(), 'W', "BE-Matica: menu registration failed");
    ok = mm::ModuleBuilder(kControlsModule, "BE-Matica Controls")
             .description("Floating control panel: move, rotate, layer controls and the block list.")
             .modId(ctx.id())
             .defaultEnabled(true)
             .hideInHudEditor(false)
             .onToggle([this](std::string_view, bool on) {
               std::lock_guard lock(mu_);
               controls_ = on;
               syncPanelLocked();
             })
             .registerModule();
    if (!ok) logMessage(ctx.logger(), 'W', "BE-Matica: controls module registration failed");
    ok = mm::ModuleBuilder(kLookModule, "BE-Matica Look-at")
             .description("Card naming the block under the crosshair.")
             .modId(ctx.id())
             .defaultEnabled(true)
             .hideInHudEditor(true)
             .registerModule();
    if (!ok) logMessage(ctx.logger(), 'W', "BE-Matica: look-at module registration failed");
    waila_.init(kLookModule);
    panel_.init(kControlsModule, ctx.id(), [this](std::string_view key, std::string_view value) {
      if (std::lock_guard lock(mu_); !unsupported_.empty()) return panel_.toast(unsupported_);  // not silently dead buttons
      onSetting(key, value);
    });
    hologram::setProgressListener([this](size_t built, size_t total) {
      panel_.setProgress(built, total);
      std::lock_guard lock(mu_);
      autoLockLocked(built, total);
      refreshMaterialsLocked();
    });
    hologram::setInventoryListener([this](const std::map<std::string, size_t> &items) {
      std::lock_guard lock(mu_);
      inventory_ = items, haveInventory_ = true;
      refreshMaterialsLocked();
    });
    hologram::setVerifyListener([this](const verify::Counts &counts, size_t total) { panel_.setVerify(counts, total); });
    const auto surface = mm::getHudSurfaceSize();
    logInfo("HUD surface " + std::to_string(static_cast<int>(surface.width)) + "x" +
            std::to_string(static_cast<int>(surface.height)));

    loadSettings();
    panel_.setScope(scopeVisible_);
    hologram::setOpacity(opacity_ / 100.0f);
    hologram::setOutlines(outlinesOn_);
    hologram::setFill(fillOn_);
    applyVerify();
    hologram::setVisible(hologramOn_);
    textured::setCacheDir(structuresDir_.parent_path() / "texture_cache");
    textured::setEnabled(texturedOn_);
    applyPanelStyle();
    applyLookLocked();
    easyplace::setEnabled(easyPlaceOn_);
    hologram::setOriginListener([this](std::array<int, 3> origin) {
      std::lock_guard lock(mu_);
      origin_ = origin, haveOrigin_ = true;
      saveSettingsLocked();
      // Keeps the Location fields current, except right after one was typed (that would reset the field).
      if (!originTyped_) publishLocked();
      originTyped_ = false;
    });
    {
      // The structure comes back where it was left, with the same rotation, mirror and layer view.
      std::lock_guard lock(mu_);
      if (rememberOn_ && !savedName_.empty() && haveOrigin_) {
        const auto origin = origin_;
        loadLocked(savedName_, &savedView_, &origin);
      }
    }
    easyplace::setAirPlace(airPlaceOn_);
    easyplace::setAutoSelect(autoSelectOn_);
    easyplace::setPrinter(printerOn_);
    easyplace::setPrinterOnServers(printerServersOn_);
    {
      std::lock_guard lock(mu_);
      syncPanelLocked();
    }
    easyplace::installAsync(
        ctx.logger(), [this](const std::string &text) { panel_.toast(text); },
        [this] {
          // Runs on the game thread right after a placement; the settings page is updated from here too.
          std::lock_guard lock(mu_);
          if (loadedName_.empty() || !loaded_ || view_.layers != View::Layers::Single) return;
          if (view_.layer + 1 >= loaded_->size[1]) {
            panel_.toast("Structure complete!");
            return;
          }
          ++view_.layer;
          hologram::setView(view_);
          saveSettingsLocked();
          panel_.toast("Layer " + std::to_string(view_.layer) + " done, now layer " + std::to_string(view_.layer + 1));
          if (scopeVisible_) refreshMaterialsLocked();
          publishLocked();
        },
        [this](bool ok, const std::string &error) {
          std::lock_guard lock(mu_);
          easyPlaceOk_ = ok;
          if (!ok) {
            const std::string msg = "Easy Place unavailable: " + error;
            if (unsupported_.empty()) status_ = msg;
            logWarn(msg);
          } else {
            logInfo("Easy Place hooks installed");
          }
          publishLocked();
        });
    hologram::installAsync(ctx.logger(), [this](bool ok, const std::string &error) {
      std::string toastMsg;
      {
        std::lock_guard lock(mu_);
        hologramOk_ = ok;
        if (!ok) {
          unsupported_ = "This BE-Matica needs Minecraft " BEMATICA_GAME;
          toastMsg = unsupported_;
          status_ = "The hologram can't start: this BE-Matica is made for Minecraft " BEMATICA_GAME
                    ". On Minecraft 1.26.60-1.26.66 use BE-Matica v0.1.3 beta 4 instead. (" + error + ")";
          logWarn(status_);
        } else {
          logInfo("Hologram hooks installed");
        }
        publishLocked();
      }
      if (!toastMsg.empty()) panel_.toast(std::move(toastMsg));
    });

    oreui::setHandler([this](const std::string &key, const std::string &value) { onSetting(key, value); });
    std::lock_guard lock(mu_);
    scanLocked();
    publishLocked();
    logInfo("ready: structures=" + structuresDir_.string() + ", style=" + kPanelStyles[panelStyle_] +
            ", files=" + std::to_string(files_.size()));
    return true;
  }

  bool disable(pl::mod::ModContext &ctx) {
    std::thread worker;
    {
      std::lock_guard lock(mu_);
      mapArtClosing_ = true;
      worker = std::move(mapArtWorker_);
    }
    if (worker.joinable()) worker.join();
    hologram::setProgressListener(nullptr);
    hologram::setVerifyListener(nullptr);
    oreui::shutdown();
    hologram::setInventoryListener(nullptr);
    stopMaterialWorker();
    hologram::setSelection({}, {});
    hologram::setOriginListener(nullptr);
    hologram::setLookListener(nullptr);
    waila_.update({});
    panel_.shutdown();
    hologram::uninstall();
    easyplace::uninstall();
    mm::clearConfigSchema(kModule);
    mm::unregisterModule(kModule);
    mm::unregisterModule(kControlsModule);
    mm::unregisterModule(kLookModule);
    logMessage(ctx.logger(), 'I', "BE-Matica disabled");
    return true;
  }

  bool unload() {
    sessionLog().close();
    return true;
  }

private:
  void logInfo(std::string_view msg) {
    if (ctx_) logMessage(ctx_->logger(), 'I', "BE-Matica: {}", msg);
  }
  void logWarn(std::string_view msg) {
    if (ctx_) logMessage(ctx_->logger(), 'W', "BE-Matica: {}", msg);
  }

  void onSetting(std::string_view key, std::string_view value) {
    if (key == "map_picture") return pickPicture();
    if (key == "import") return importFile();
    std::lock_guard lock(mu_);
    if (publishing_) return;  // the launcher echoing values from the page we are setting
    sessionLog().write('I', "setting " + std::string(key) + "=" + std::string(value));
    if (key == "save_log") {
      logStatus_ = sessionLog().save("/sdcard/Download");
      panel_.toast(logStatus_);
      publishLocked();
      return;
    }
    if (key == "oreui_open") {
      status_ = oreui::open(schemaJson_) ? "" : "The Ore UI menu needs the LeviDDUI mod and an open world";
      publishLocked();
      return;
    }
    if (key.starts_with("map_")) {
      if (key == "map_create") createMapArtLocked();
      else if (!setMapOption(key, value)) return;
      publishLocked();
      return;
    }
    if (onSubstituteLocked(key, value) || onCaptureLocked(key, value)) return;
    if (key == "file") {
      // The launcher can send the chosen file again on its own; reloading would drop substitutions.
      if (value == loadedName_) return;
      loadLocked(std::string(value));
    } else if (key == "folder" || key == "folder_download") {
      folderDir_ = key == "folder" ? fs::path(std::string(value)) : fs::path("/sdcard/Download");
      saveSettingsLocked();
      if (scanLocked())
        status_ = std::to_string(files_.size()) + " structures found" + (folderDir_.empty() ? "" : " (incl. " + folderDir_.string() + ")");
    } else if (key == "refresh") {
      if (scanLocked())
        status_ = files_.empty() ? "No structures yet" : std::to_string(files_.size()) + " structures found";
    } else if (key == "panelstyle") {
      const auto style = oreui::parsePanelStyle(value);
      if (!style || *style == panelStyle_) return;
      panelStyle_ = *style;
      applyPanelStyle();
      panel_.restyle();
      saveSettingsLocked();
    } else if (key == "mcstyle") {
      const int style = oreui::parseBool(value) ? 1 : 0;
      if (style == panelStyle_) return;
      panelStyle_ = style;
      applyPanelStyle();
      panel_.restyle();
      saveSettingsLocked();
    } else if (key == "textured") {
      const bool on = oreui::parseBool(value);
      if (on == texturedOn_) return;
      texturedOn_ = on;
      textured::setEnabled(texturedOn_);
      saveSettingsLocked();
    } else if (key == "hologram") {
      const bool on = oreui::parseBool(value);
      if (on == hologramOn_) return;
      hologramOn_ = on;
      hologram::setVisible(enabled_ && hologramOn_);
      saveSettingsLocked();
    } else if (key == "easyplace") {
      const bool on = oreui::parseBool(value);
      if (on == easyPlaceOn_) return;
      easyPlaceOn_ = on;
      easyplace::setEnabled(easyPlaceOn_);
      saveSettingsLocked();
    } else if (key == "printer") {
      const bool on = oreui::parseBool(value);
      if (on == printerOn_) return;
      printerOn_ = on;
      easyplace::setPrinter(printerOn_);
      saveSettingsLocked();
    } else if (key == "printer_servers") {
      const bool on = oreui::parseBool(value);
      if (on == printerServersOn_) return;
      printerServersOn_ = on;
      easyplace::setPrinterOnServers(printerServersOn_);
      saveSettingsLocked();
    } else if (key == "paste") {
      if (loadedName_.empty()) return panel_.toast("Load a structure first");
      if (!easyplace::inLocalWorld()) return panel_.toast("Paste works in singleplayer or your own world only");
      easyplace::paste();
      return;
    } else if (key == "autoselect") {
      const bool on = oreui::parseBool(value);
      if (on == autoSelectOn_) return;
      autoSelectOn_ = on;
      easyplace::setAutoSelect(autoSelectOn_);
      saveSettingsLocked();
    } else if (key == "airplace") {
      const bool on = oreui::parseBool(value);
      if (on == airPlaceOn_) return;
      airPlaceOn_ = on;
      easyplace::setAirPlace(airPlaceOn_);
      saveSettingsLocked();
    } else if (key == "lock") {
      const bool on = oreui::parseBool(value);
      if (on == locked_) return;
      locked_ = on;
      saveSettingsLocked();
      panel_.toast(locked_ ? "Placement locked" : "Placement unlocked");
    } else if (key == "scope") {
      scopeVisible_ = value == "visible";
      panel_.setScope(scopeVisible_);
      saveSettingsLocked();
      refreshMaterialsLocked();
      return;
    } else if (key == "autolock" || key == "remember") {
      const bool on = oreui::parseBool(value);
      bool &flag = key == "autolock" ? autoLockOn_ : rememberOn_;
      if (on == flag) return;
      flag = on;
      saveSettingsLocked();
    } else if (key == "autolock_pct") {
      const int v = std::clamp(std::atoi(std::string(value).c_str()), 1, 100);
      if (v == autoLockPct_) return;
      autoLockPct_ = v;
      saveSettingsLocked();
      publishLocked(false);  // keep schemaJson_/Ore UI current without resetting a dragged launcher slider
      return;
    } else if (key == "origin_x" || key == "origin_y" || key == "origin_z") {
      // Typed coordinates apply once they are a whole number; half-typed text ("-") is ignored.
      const std::string text(value);
      char *end = nullptr;
      const long v = std::strtol(text.c_str(), &end, 10);
      if (text.empty() || *end || locked_) {
        if (locked_) panel_.toast("Placement is locked");
        return;
      }
      origin_[key.back() - 'x'] = static_cast<int>(v);
      originTyped_ = true;
      hologram::setOrigin(origin_);
      publishLocked(false);
      return;
    } else if (key == "move") {
      if (locked_) return panel_.toast("Placement is locked");
      hologram::moveToPlayer();
      status_ = "Hologram moved to you";
      panel_.toast(status_);
    } else if (onPlacementLocked(key, value)) {
      return;  // hologram-only change; the page stays as it is
    } else if (key == "lookat") {
      const bool on = oreui::parseBool(value);
      if (on == lookOn_) return;
      lookOn_ = on;
      applyLookLocked();
      saveSettingsLocked();
    } else if (key == "helplang") {
      const std::string lang = value == "en" || value == "es" || value == "pt" ? std::string(value) : "auto";
      if (lang == helpLang_) return;
      helpLang_ = lang;
      saveSettingsLocked();
    } else if (key == "outlines" || key == "fill") {
      const bool on = oreui::parseBool(value);
      bool &flag = key == "outlines" ? outlinesOn_ : fillOn_;
      if (on == flag) return;
      flag = on;
      hologram::setOutlines(outlinesOn_);
      hologram::setFill(fillOn_);
      saveSettingsLocked();
    } else if (key.starts_with("verify")) {
      const bool on = oreui::parseBool(value);
      const int n = std::clamp(std::atoi(std::string(value).c_str()), 0, 100);
      if (key == "verify") { if (on == verify_.on) return; verify_.on = on; }
      else if (key == "verify_progress") { if (on == verify_.progressLine) return; verify_.progressLine = on; }
      else if (key == "verify_wrong") { if (on == verify_.wrongBlock) return; verify_.wrongBlock = on; }
      else if (key == "verify_orient") { if (on == verify_.wrongOrientation) return; verify_.wrongOrientation = on; }
      else if (key == "verify_extra") { if (on == verify_.extra) return; verify_.extra = on; }
      else if (key == "verify_fill") { if (n == verify_.fillOpacity) return; verify_.fillOpacity = n; }
      else if (key == "verify_outline") { if (n == verify_.outlineOpacity) return; verify_.outlineOpacity = n; }
      else return;
      applyVerify();
      saveSettingsLocked();
      if (key.ends_with("fill") || key.ends_with("outline")) {
        publishLocked(false);  // slider: keep schemaJson_/Ore UI in sync without resetting launcher drag
        return;
      }
    } else if (key == "opacity") {
      const int v = std::clamp(std::atoi(std::string(value).c_str()), 10, 100);
      if (v == opacity_) return;
      opacity_ = v;
      hologram::setOpacity(opacity_ / 100.0f);
      saveSettingsLocked();
      publishLocked(false);
      return;
    } else {
      return;
    }
    publishLocked();
  }

  // Nudge, rotate, mirror and layer controls. Returns false if `key` isn't one of them.
  bool onPlacementLocked(std::string_view key, std::string_view value) {
    static constexpr struct {
      const char *key;
      int dx, dy, dz;
    } kNudges[] = {{"up", 0, 1, 0}, {"down", 0, -1, 0}};
    // The D-pad follows the player's view: x is to the right, z is forward.
    static constexpr struct {
      const char *key;
      int right, forward;
    } kViewNudges[] = {{"forward", 0, 1}, {"back", 0, -1}, {"left", -1, 0}, {"right", 1, 0}};
    const bool moves = key == "rotate" || key == "mirror" ||
                       std::any_of(std::begin(kNudges), std::end(kNudges), [&](const auto &n) { return key == n.key; }) ||
                       std::any_of(std::begin(kViewNudges), std::end(kViewNudges), [&](const auto &n) { return key == n.key; });
    if (moves && locked_) {
      panel_.toast("Placement is locked");
      return true;
    }
    for (const auto &n : kNudges)
      if (key == n.key) {
        hologram::nudge(n.dx, n.dy, n.dz);
        return true;
      }
    for (const auto &n : kViewNudges)
      if (key == n.key) {
        hologram::nudgeView(n.forward, n.right);
        return true;
      }
    const int maxLayer = loadedName_.empty() || !loaded_ ? 0 : loaded_->size[1] - 1;
    if (key == "rotate") {
      view_.rotation = (view_.rotation + 1) % 4;
    } else if (key == "mirror") {
      view_.mirror = !view_.mirror;
    } else if (key == "layers") {
      view_.layers = value == "single" ? View::Layers::Single
                     : value == "upto" ? View::Layers::UpTo
                                       : View::Layers::All;
    } else if (key == "layer") {
      view_.layer = std::clamp(std::atoi(std::string(value).c_str()) - 1, 0, maxLayer);
    } else if (key == "layer_up" || key == "layer_down") {
      view_.layer = std::clamp(view_.layer + (key == "layer_up" ? 1 : -1), 0, maxLayer);
      if (view_.layers == View::Layers::All) view_.layers = View::Layers::Single;
      hologram::setView(view_);
      saveSettingsLocked();
      if (scopeVisible_) refreshMaterialsLocked();
      publishLocked();  // keeps the layer slider in step with the buttons
      return true;
    } else {
      return false;
    }
    hologram::setView(view_);
    saveSettingsLocked();
    syncLayerLocked();
    if (scopeVisible_) refreshMaterialsLocked();
    return true;
  }

  // Locks placement once the build passes the auto-lock percentage. Only on the way up past it, so a structure
  // that comes back already past it, or one unlocked by hand, stays as the user left it.
  void autoLockLocked(size_t built, size_t total) {
    if (total == 0) return;
    const int pct = static_cast<int>(built * 100 / total), last = lastPct_;
    lastPct_ = pct;
    if (!autoLockOn_ || locked_ || last < 0 || last >= autoLockPct_ || pct < autoLockPct_) return;
    locked_ = true;
    saveSettingsLocked();
    panel_.toast("Placement locked at " + std::to_string(pct) + "% built");
    publishLocked();
  }

  void addSettingsNodesLocked(mm::ConfigSchemaBuilder &schema) {
    using N = mm::ConfigNodeV2;
    using T = mm::ConfigControlTypeV2;
    auto flag = [](bool on) { return on ? "true" : "false"; };
    schema.node(N{.id = "lock", .key = "lock", .category = "settings", .title = "Lock placement",
                  .description = "Stops moving, rotating and mirroring the structure. Also the padlock on the panel.",
                  .section = "Placement", .type = T::Toggle, .defaultValue = "false", .currentValue = flag(locked_),
                  .hasCurrentValue = true});
    schema.node(N{.id = "autolock", .key = "autolock", .category = "settings", .title = "Auto-lock",
                  .description = "Lock the placement by itself once this much of the structure is built.",
                  .section = "Placement", .type = T::Toggle, .defaultValue = "true",
                  .currentValue = flag(autoLockOn_), .hasCurrentValue = true});
    schema.node(N{.id = "autolock_pct", .key = "autolock_pct", .category = "settings", .title = "Auto-lock at",
                  .section = "Placement", .type = T::SliderInt, .defaultValue = "10",
                  .currentValue = std::to_string(autoLockPct_), .hasCurrentValue = true, .minValue = "1",
                  .maxValue = "100", .step = "1", .unit = "%",
                  .visibleWhen = {{.key = "autolock", .op = mm::ConfigConditionOpV2::Truthy}}});
    schema.node(N{.id = "remember", .key = "remember", .category = "settings", .title = "Remember placement",
                  .description = "Bring the structure back where it was when the game restarts or you rejoin.",
                  .section = "Placement", .type = T::Toggle, .defaultValue = "true",
                  .currentValue = flag(rememberOn_), .hasCurrentValue = true});
    schema.node(N{.id = "lookat", .key = "lookat", .category = "settings", .title = "Look-at info",
                  .description = "Name the block under the crosshair, and what the structure wants in its place.",
                  .type = T::Toggle, .defaultValue = "true", .currentValue = flag(lookOn_), .hasCurrentValue = true});
    schema.node(N{.id = "save_log", .key = "save_log", .category = "settings", .title = "Save log to Downloads",
                  .description = logStatus_.empty() ? "Save recent sessions for a bug report (up to 512 KB)." : logStatus_,
                  .section = "Diagnostics", .type = T::Button});
    if (loadedName_.empty()) return;
    static constexpr const char *kAxes[][2] = {{"origin_x", "X"}, {"origin_y", "Y"}, {"origin_z", "Z"}};
    for (int k = 0; k < 3; ++k)
      schema.node(N{.id = kAxes[k][0], .key = kAxes[k][0], .category = "settings", .title = kAxes[k][1],
                    .description = k == 0 ? "World position of the structure's corner. Type a number to move it there."
                                          : "",
                    .section = "Location", .type = T::Text, .currentValue = std::to_string(origin_[k]),
                    .hasCurrentValue = true, .placeholder = "0", .maxLength = 9, .disabled = locked_});
  }

  // Android keeps the user's language in a system property; the first two letters pick the help language.
  static help::Lang deviceLang() {
    char locale[PROP_VALUE_MAX] = "";
    if (!__system_property_get("persist.sys.locale", locale)) __system_property_get("ro.product.locale", locale);
    return help::langForLocale(locale);
  }

  // The Help tab: a language picker, then one Info row per topic.
  void addHelpNodes(mm::ConfigSchemaBuilder &schema) const {
    using N = mm::ConfigNodeV2;
    const help::Lang lang = helpLang_ == "en"   ? help::Lang::English
                            : helpLang_ == "es" ? help::Lang::Spanish
                            : helpLang_ == "pt" ? help::Lang::Portuguese
                                                : deviceLang();
    N pick{.id = "helplang", .key = "helplang", .category = "help", .title = help::languageLabel(lang),
           .type = mm::ConfigControlTypeV2::Choice, .choiceStyle = mm::ConfigChoiceStyleV2::Dropdown,
           .defaultValue = "auto", .currentValue = helpLang_, .hasCurrentValue = true};
    pick.options = {{.value = "auto", .label = "Auto"},
                    {.value = "en", .label = "English"},
                    {.value = "es", .label = "Espa\u00F1ol"},
                    {.value = "pt", .label = "Portugu\u00EAs"}};
    schema.node(std::move(pick));
    const auto topics = help::topics(lang);
    for (size_t k = 0; k < topics.size(); ++k)
      schema.node(N{.id = "help" + std::to_string(k), .category = "help", .title = topics[k].title,
                    .description = topics[k].text, .type = mm::ConfigControlTypeV2::Info});
  }

  void syncLayerLocked() {
    panel_.setLayer(view_.layer, loadedName_.empty() || !loaded_ ? 0 : loaded_->size[1], view_.layers != View::Layers::All);
    panel_.setState(hologramOn_, easyPlaceOn_, view_.mirror, locked_);
  }

  // Converts a Java Litematica schematic and keeps it as <name>.mcstructure next to the others.
  void importLitematicLocked(const std::string &path, const std::string &name) {
    Structure s;
    LitematicInfo info;
    std::string error;
    if (!loadLitematicFile(path, s, info, error)) {
      status_ = "Could not convert: " + error;
      return;
    }
    const std::string outName = fs::path(name).stem().string() + ".mcstructure";
    {
      const auto bytes = saveMcstructure(s);
      std::ofstream out(structuresDir_ / outName, std::ios::binary);
      if (!out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        status_ = "Could not save converted file";
        return;
      }
    }
    scanLocked();
    // Show the structure already in memory rather than reading back the file just written.
    showLocked(outName, std::move(s));
    status_ = "Converted " + name + " to " + outName;
    if (!info.unknownBlocks.empty())
      status_ += " (" + std::to_string(info.unknownBlocks.size()) + " Java block types have no Bedrock match and were left out)";
  }

  void pickPicture() {
    if (pl::input::openDocument("image/*", [this](const pl::input::DocumentResult &r) {
      std::lock_guard lock(mu_);
      if (mapArtClosing_) return;
      if (r.success) {
        picturePath_ = r.path;
        pictureName_ = fs::path(r.displayName.empty() ? r.path : r.displayName).filename().string();
        status_ = "Selected " + pictureName_;
      } else if (!r.error.empty()) status_ = r.error;
      publishLocked();
    })) return;
    std::lock_guard lock(mu_);
    status_ = "Picture picker unavailable";
    publishLocked();
  }

  void createMapArtLocked() {
    if (mapArtClosing_ || creatingMapArt_) return;
    if (picturePath_.empty()) { status_ = "Choose a picture first"; return; }
    if (mapArtWorker_.joinable()) mapArtWorker_.join();
    creatingMapArt_ = true;
    status_ = "Creating map art from " + pictureName_;
    mapArtWorker_ = std::thread([this, path = picturePath_, picture = pictureName_, options = mapOptions_,
                                 folder = structuresDir_] {
      std::string name, error;
      try {
        Image image;
        mapart::Result result;
        if (mapart::readPicture(path, image, error) && mapart::generate(image, options, result, error)) {
          image = {};
          auto stem = fs::path(picture).stem().string() + "_mapart";
          name = writeMapArt(folder, stem, saveMcstructure(result.structure), error);
        }
      } catch (const std::bad_alloc &) {
        error = "Not enough memory. Try a smaller picture or fewer maps.";
      }
      std::lock_guard lock(mu_);
      creatingMapArt_ = false;
      if (mapArtClosing_) return;
      if (name.empty()) status_ = error;
      else if (scanLocked()) status_ = "Created " + name + ". Select it in Structure.";
      publishLocked();
    });
  }

  static std::string writeMapArt(const fs::path &folder, const std::string &stem,
                                 const std::vector<uint8_t> &bytes, std::string &error) {
    // Repeated creates preserve previous builds, including structures copied in by the owner.
    for (unsigned n = 1; ; ++n) {
      std::string name = stem + (n == 1 ? "" : "_" + std::to_string(n)) + ".mcstructure";
      auto path = folder / name;
      FILE *f = std::fopen(path.c_str(), "wbx");
      if (!f) {
        if (errno == EEXIST) continue;
        error = "Could not create " + name;
        return {};
      }
      bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
      if (std::fclose(f) != 0 || !ok) {
        std::error_code ec;
        fs::remove(path, ec);
        error = "Could not finish writing " + name;
        return {};
      }
      return name;
    }
  }

  bool setMapOption(std::string_view key, std::string_view value) {
    if (key == "map_palette") {
      editPalette_ = oreui::parseBool(value);
      return true;
    }
    if (value.size() != 1 || value[0] < '0' || value[0] > '3') return false;
    int i = value[0] - '0';
    if (key == "map_width") mapOptions_.mapsX = i+1;
    else if (key == "map_length") mapOptions_.mapsZ = i+1;
    else if (key == "map_mode" && i < 2) mapOptions_.staircase = i == 1;
    else if (key == "map_sampling" && i < 2) mapOptions_.nearest = i == 1;
    else if (key == "map_dither") mapOptions_.dither = static_cast<mapart::Dither>(i);
    else {
      for (size_t k = 0; k < std::size(mapart::colors); ++k)
        if (key == std::string("map_color_") + mapart::colors[k].block && i <= (mapart::colors[k].alternative ? 2 : 1)) {
          mapOptions_.choices[k] = i-1;
          return true;
        }
      return false;
    }
    return true;
  }

  void addMapArtNodes(mm::ConfigSchemaBuilder &schema) {
    using N = mm::ConfigNodeV2;
    using T = mm::ConfigControlTypeV2;
    auto choice = [&](std::string key, std::string title, int selected, std::initializer_list<const char *> labels) {
      N node{.id = key, .key = key, .category = "main", .title = title, .section = "Map art", .type = T::Choice,
             .choiceStyle = mm::ConfigChoiceStyleV2::Dropdown, .currentValue = std::to_string(selected), .hasCurrentValue = true};
      for (auto label : labels)
        if (label) node.options.push_back({.value = std::to_string(node.options.size()), .label = label});
      schema.node(std::move(node));
    };
    schema.node(N{.id = "map_picture", .key = "map_picture", .category = "main", .title = "Choose picture",
                  .description = pictureName_.empty() ? "Pick a PNG or JPEG." : pictureName_, .section = "Map art", .type = T::Button});
    if (pictureName_.empty()) return;
    choice("map_width", "Maps wide", mapOptions_.mapsX-1, {"1","2","3","4"});
    choice("map_length", "Maps long", mapOptions_.mapsZ-1, {"1","2","3","4"});
    choice("map_mode", "Build mode", mapOptions_.staircase, {"Flat","Staircase"});
    choice("map_sampling", "Resampling", mapOptions_.nearest, {"Area average","Nearest (pixel art)"});
    choice("map_dither", "Dithering", int(mapOptions_.dither), {"None","Floyd–Steinberg","Atkinson","Stucki"});
    schema.node(N{.id = "map_palette", .key = "map_palette", .category = "main", .title = "Edit color palette",
                  .section = "Map art", .type = T::Toggle, .currentValue = editPalette_ ? "true" : "false", .hasCurrentValue = true});
    if (editPalette_) {
      for (size_t i = 0; i < std::size(mapart::colors); ++i) {
        const auto &c = mapart::colors[i];
        choice(std::string("map_color_")+c.block, c.block, mapOptions_.choices[i]+1, {"Disabled", c.block, c.alternative});
      }
    }
    schema.node(N{.id = "map_create", .key = "map_create", .category = "main", .title = "Create",
                  .description = mapOptions_.staircase ? "Place the reference row one block north of the map edge."
                                                       : "Align the art with the map edge. Level the ground immediately north.",
                  .section = "Map art", .type = T::Button, .disabled = creatingMapArt_});
  }

  void importFile() {
    bool started = pl::input::openDocument("*/*", [this](const pl::input::DocumentResult &r) {
      std::lock_guard lock(mu_);
      if (!r.success) {
        if (!r.error.empty()) status_ = "Import failed: " + r.error;
      } else {
        // Only the name is kept, so a crafted display name can't write outside the folder.
        std::string name = fs::path(r.displayName.empty() ? r.path : r.displayName).filename().string();
        Structure probe;
        std::string error;
        if (fs::path(name).extension() == ".litematic") {
          importLitematicLocked(r.path, name);
        } else if (fs::path(name).extension() != ".mcstructure") {
          status_ = "Pick a .mcstructure or .litematic file";
        } else if (!loadStructureFile(r.path, probe, error)) {
          status_ = "Not a valid structure: " + error;
        } else {
          std::error_code ec;
          fs::copy_file(r.path, structuresDir_ / name, fs::copy_options::overwrite_existing, ec);
          if (ec) {
            status_ = "Could not save file: " + ec.message();
          } else {
            scanLocked();
            showLocked(name, std::move(probe));
          }
        }
      }
      if (!status_.empty()) logMessage(ctx_->logger(), 'I', "BE-Matica import: {}", status_);
      publishLocked();
    });
    if (!started) {
      std::lock_guard lock(mu_);
      status_ = "File picker unavailable";
      publishLocked();
    }
  }

  // Options set in the launcher's mod settings before the game starts.
  void loadLauncherConfig(const fs::path &file) {
    std::ifstream in(file);
    const auto json = nlohmann::json::parse(in, nullptr, false);
    if (json.is_object() && json.value("structure_folder", nlohmann::json()).is_string())
      folderDir_ = json["structure_folder"].get<std::string>();
    logMessage(ctx_->logger(), 'I', "BE-Matica: structure folder from launcher settings: '{}'", folderDir_.string());
  }

  // False when the structure folder could not be read (status_ then says so).
  bool scanLocked() {
    files_.clear();
    std::vector<fs::path> dirs{structuresDir_}, unreadable;
    if (!folderDir_.empty()) dirs.push_back(folderDir_);
    paths_ = findStructures(dirs, &unreadable);
    for (const auto &p : paths_) files_.push_back(p.filename().string());
    if (unreadable.empty()) return true;
    status_ = "Can't read " + folderDir_.string() + ": check the path, and give LeviLauncher All files access";
    logMessage(ctx_->logger(), 'W', "BE-Matica: {}", status_);
    return false;
  }

  // The imported copy wins over a file of the same name in the structure folder, as in the list.
  fs::path structurePathLocked(const std::string &name) const {
    const auto file = fs::path(name).filename();
    for (const auto &p : paths_)
      if (p.filename() == file) return p;
    return structuresDir_ / file;
  }

  // `view` and `origin` restore a saved placement; without them the structure appears at the player, or at the
  // current spot while placement is locked.
  void loadLocked(const std::string &name, const View *view = nullptr, const std::array<int, 3> *origin = nullptr) {
    Structure s;
    std::string error;
    if (!loadStructureFile(structurePathLocked(name), s, error)) {
      status_ = "Failed to load " + name + ": " + error;
      logWarn(status_);
      return;
    }
    showLocked(name, std::move(s), view, origin);
  }

  void showLocked(const std::string &name, Structure &&s, const View *view = nullptr,
                  const std::array<int, 3> *origin = nullptr) {
    unpowerBlocks(s);
    original_ = std::make_shared<const Structure>(std::move(s));
    loadedName_ = name;
    ++matGen_;
    // Substitutions belong to one placement: only a restored placement (`view` given) keeps them.
    if (!view) subs_.clear();
    originalNames_.clear();
    for (const auto &m : countMaterials(*original_)) originalNames_.push_back(m.name);
    applySubsLocked();
    status_ = "Loaded " + name;
    panel_.setContent(name.substr(0, name.rfind('.')), unbuilt(materials_));
    view_ = view ? *view : View{};
    lastPct_ = -1;
    hologram::setView(view_);
    const bool keep = origin || (locked_ && haveOrigin_);
    hologram::show(loaded_, !keep);
    if (keep) hologram::setOrigin(origin ? *origin : origin_);
    saveSettingsLocked();
    syncLayerLocked();
    size_t blocks = 0;
    for (const auto &m : materials_) blocks += m.count;
    logInfo("Hologram loaded " + name + " (" + sizeText(*loaded_) + ", " + std::to_string(blocks) + " blocks)");
  }

  // loaded_ = the structure as read, with every substitution applied in order (shares original_ when none are active).
  void applySubsLocked() {
    loaded_ = applySubstitutions(original_, subs_);
    materials_ = loaded_ ? countMaterials(*loaded_) : std::vector<Material>{};
    for (auto &m : materials_) m.was = wasLocked(m.name);
  }

  // Shows the substituted structure in place: same origin and view, Easy Place and progress follow it.
  void resubLocked() {
    ++matGen_;
    applySubsLocked();
    panel_.setContent(loadedName_.substr(0, loadedName_.rfind('.')), unbuilt(materials_));
    lastPct_ = -1;
    hologram::show(loaded_, false);
    saveSettingsLocked();
    publishLocked();
  }

  void addSubLocked(const std::string &from, std::string to) {
    if (to.rfind("minecraft:", 0) == 0) to.erase(0, 10);
    if (to.empty() || to == from) return;
    subs_.emplace_back(from, to);
    resubLocked();
    size_t now = 0;
    for (const auto &m : materials_)
      if (m.name == to) now = m.count;
    logMessage(ctx_->logger(), 'I', "BE-Matica: substitute {} -> {} ({} {} now)", from, to, now, to);
    panel_.toast(from + " \u2192 " + to);
  }

  // The list as it is before the hologram has checked the world: everything still to build.
  static std::vector<Material> unbuilt(std::vector<Material> materials) {
    for (auto &m : materials) m.missing = m.count;
    return materials;
  }

  // Schedules a material-list refresh on the background worker so the render thread never walks the structure.
  void refreshMaterialsLocked() {
    if (loadedName_.empty() || !loaded_) return;
    {
      std::lock_guard mlock(matMu_);
      matDirty_ = true;
    }
    matCv_.notify_one();
  }

  void startMaterialWorker() {
    stopMaterialWorker();
    {
      std::lock_guard mlock(matMu_);
      matStop_ = false;
      matDirty_ = false;
    }
    matWorker_ = std::thread([this] { materialWorkerLoop(); });
  }

  void stopMaterialWorker() {
    {
      std::lock_guard mlock(matMu_);
      matStop_ = true;
    }
    matCv_.notify_all();
    if (matWorker_.joinable()) matWorker_.join();
  }

  void materialWorkerLoop() {
    while (true) {
      {
        std::unique_lock mlock(matMu_);
        matCv_.wait(mlock, [this] { return matDirty_ || matStop_; });
        if (matStop_) return;
        matDirty_ = false;
      }
      std::shared_ptr<const Structure> s;
      std::array<int, 3> origin{};
      View view;
      bool scope = false;
      std::optional<std::map<std::string, size_t>> inv;
      std::vector<std::string> origNames;
      std::vector<std::pair<std::string, std::string>> subs;
      uint64_t gen = 0;
      {
        std::lock_guard lock(mu_);
        if (loadedName_.empty() || !loaded_) continue;
        s = loaded_;
        origin = origin_;
        view = view_;
        scope = scopeVisible_;
        if (haveInventory_) inv = inventory_;
        origNames = originalNames_;
        subs = subs_;
        gen = matGen_;
      }
      const auto placed = hologram::placedCells();
      auto mats = materialProgress(*s, origin, view, scope, placed, inv ? &*inv : nullptr);
      for (auto &m : mats) m.was = wasFor(origNames, subs, m.name);
      {
        std::lock_guard lock(mu_);
        if (gen == matGen_) panel_.setMaterials(std::move(mats));
      }
      std::unique_lock mlock(matMu_);
      matCv_.wait_for(mlock, std::chrono::milliseconds(150), [this] { return matStop_; });
      if (matStop_) return;
    }
  }

  // --- Capture: a box of the world saved as a .mcstructure ---

  std::optional<std::array<int, 3>> capturePointLocked(int k) const {
    const auto &c = capCoord_[k];
    if (!c[0] || !c[1] || !c[2]) return std::nullopt;
    return std::array<int, 3>{*c[0], *c[1], *c[2]};
  }

  void syncSelectionLocked() { hologram::setSelection(capturePointLocked(0), capturePointLocked(1)); }

  std::string selectionTextLocked() const {
    const auto a = capturePointLocked(0), b = capturePointLocked(1);
    if (!a || !b) return "Set point 1 and point 2 to select a box.";
    const Box box = boxOf(*a, *b);
    if (const std::string error = checkBox(box); !error.empty()) return error;
    const auto size = box.size();
    return "Selection " + std::to_string(size[0]) + " x " + std::to_string(size[1]) + " x " + std::to_string(size[2]) +
           " = " + std::to_string(box.volume()) + " blocks";
  }

  // Keys: cap1_me / cap1_look / cap1_x|y|z (and cap2_...), cap_name, cap_go, cap_clear. Returns false if `key` isn't one.
  bool onCaptureLocked(std::string_view key, std::string_view value) {
    if (key == "cap_name") {
      captureName_ = std::string(value);
      return true;
    }
    if (key == "cap_go") {
      startCaptureLocked();
      return true;
    }
    if (key == "cap_clear") {
      capCoord_ = {};
      syncSelectionLocked();
      status_ = selectionTextLocked();
      publishLocked();
      return true;
    }
    if (key.size() < 6 || key.substr(0, 3) != "cap" || (key[3] != '1' && key[3] != '2') || key[4] != '_') return false;
    const int k = key[3] - '1';
    const std::string_view what = key.substr(5);
    if (what == "me" || what == "look") {
      std::array<int, 3> cell{};
      if (!(what == "me" ? hologram::playerCell(cell) : hologram::lookedCell(cell))) {
        panel_.toast(what == "me" ? "Your position is not known yet" : "Aim at a block first (Show hologram must be on)");
        return true;
      }
      for (int a = 0; a < 3; ++a) capCoord_[k][a] = cell[a];
      syncSelectionLocked();
      status_ = selectionTextLocked();
      publishLocked();
      return true;
    }
    if (what.size() != 1 || (what[0] != 'x' && what[0] != 'y' && what[0] != 'z')) return false;
    // Typed coordinates apply once they are a whole number; half-typed text ("-") changes nothing, an empty box unsets it.
    const std::string text(value);
    char *end = nullptr;
    const long v = std::strtol(text.c_str(), &end, 10);
    auto &slot = capCoord_[k][what[0] - 'x'];
    if (text.empty()) slot.reset();
    else if (*end) return true;
    else slot = static_cast<int>(v);
    syncSelectionLocked();  // no page rebuild: it would reset the field being typed in
    return true;
  }

  static std::string safeFileName(std::string name) {
    for (const std::string ext : {".mcstructure", ".litematic"})
      if (name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0) name.resize(name.size() - ext.size());
    for (char &c : name)
      if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = c == ' ' ? '_' : '-';
    return name.empty() ? "capture" : name;
  }

  void startCaptureLocked() {
    const auto a = capturePointLocked(0), b = capturePointLocked(1);
    if (capturing_) return panel_.toast("A capture is already running");
    if (!a || !b) return panel_.toast("Set point 1 and point 2 first");
    const Box box = boxOf(*a, *b);
    if (const std::string error = checkBox(box); !error.empty()) {
      status_ = error;
      publishLocked();
      return panel_.toast(error);
    }
    if (!hologramOk_ || !hologram::inWorld()) return panel_.toast("Join a world first");
    capturing_ = true;
    status_ = "Capturing " + std::to_string(box.volume()) + " blocks...";
    publishLocked();
    std::thread([this, box, name = safeFileName(captureName_)] {
      // The state names to look for come from the Bedrock block table; reading it takes a moment, so not on the game thread.
      const auto &blocks = BlockMap::bedrockBlocks();
      std::vector<std::string> keys;
      for (const auto &b : blocks)
        for (const auto &k : b.states.keys)
          if (std::find(keys.begin(), keys.end(), k) == keys.end()) keys.push_back(k);
      easyplace::setStateKeys(std::move(keys));
      const int32_t version = blocks.empty() ? 0 : blocks.front().version;
      const bool started = hologram::startCapture(
          box, [this](size_t done, size_t total) { panel_.toast("Capturing " + std::to_string(done * 100 / total) + "%"); },
          [this, name, version](hologram::CaptureOutcome &&out) {
            // Saving writes megabytes: not on the render thread.
            std::thread([this, name, version, out = std::move(out)]() mutable { finishCapture(name, version, std::move(out)); }).detach();
          });
      if (!started) {
        std::lock_guard lock(mu_);
        capturing_ = false;
        status_ = "Capture could not start (the world hook is not ready)";
        publishLocked();
      }
    }).detach();
  }

  void finishCapture(const std::string &name, int32_t version, hologram::CaptureOutcome &&out) {
    std::string result;
    if (!out.ok) {
      result = out.error;
    } else {
      for (auto &bs : out.structure.palette) bs.version = version;
      // Never overwrite an earlier capture: a taken name gets a number.
      fs::path file = structuresDir_ / (name + ".mcstructure");
      std::error_code ec;
      for (int n = 2; fs::exists(file, ec); ++n) file = structuresDir_ / (name + "_" + std::to_string(n) + ".mcstructure");
      const auto bytes = saveMcstructure(out.structure);
      std::ofstream stream(file, std::ios::binary);
      if (!stream.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        result = "Could not save " + file.filename().string();
      else
        result = "Captured " + sizeText(out.structure) + " to " + file.filename().string() + (out.note.empty() ? "" : ". " + out.note);
    }
    std::lock_guard lock(mu_);
    capturing_ = false;
    scanLocked();
    status_ = result;
    logMessage(ctx_->logger(), 'I', "BE-Matica capture: {}", result);
    panel_.toast(out.ok ? "Capture saved" : "Capture failed");
    publishLocked();
  }

  void addCaptureNodesLocked(mm::ConfigSchemaBuilder &schema) {
    using N = mm::ConfigNodeV2;
    using T = mm::ConfigControlTypeV2;
    schema.node(N{.id = "cap_help", .category = "capture", .title = "Save part of the world as a structure",
                  .description = "Set two corners, then Capture. Aim at a block and use Looked-at block, or stand "
                                 "there and use My position. Show hologram must be on to see the box and to use the "
                                 "looked-at block. Chests' contents, entities and waterlogging are not saved.",
                  .type = T::Info});
    for (int k = 0; k < 2; ++k) {
      const std::string id = "cap" + std::to_string(k + 1), section = "Point " + std::to_string(k + 1);
      schema.node(N{.id = id + "_me", .key = id + "_me", .category = "capture", .title = "Use my position",
                    .section = section, .type = T::Button});
      schema.node(N{.id = id + "_look", .key = id + "_look", .category = "capture", .title = "Use looked-at block",
                    .section = section, .type = T::Button});
      for (int a = 0; a < 3; ++a) {
        const std::string axis(1, "XYZ"[a]), key = id + "_" + static_cast<char>('x' + a);
        schema.node(N{.id = key, .key = key, .category = "capture", .title = axis, .section = section, .type = T::Text,
                      .currentValue = capCoord_[k][a] ? std::to_string(*capCoord_[k][a]) : "", .hasCurrentValue = true,
                      .placeholder = "0", .maxLength = 9});
      }
    }
    schema.node(N{.id = "cap_name", .key = "cap_name", .category = "capture", .title = "File name",
                  .description = "Saved in the structures folder as <name>.mcstructure; an existing file is never overwritten.",
                  .section = "Save", .type = T::Text, .currentValue = captureName_, .hasCurrentValue = true,
                  .placeholder = "capture", .maxLength = 40});
    schema.node(N{.id = "cap_go", .key = "cap_go", .category = "capture", .title = "Capture", .section = "Save",
                  .type = T::Button, .disabled = capturing_});
    schema.node(N{.id = "cap_clear", .key = "cap_clear", .category = "capture", .title = "Clear selection",
                  .section = "Save", .type = T::Button});
    schema.node(N{.id = "cap_status", .category = "capture", .title = selectionTextLocked(), .section = "Save", .type = T::Info});
  }

  // The original blocks that now show as `name`, e.g. "smooth_stone" for a cobblestone that replaced it.
  static std::string wasFor(const std::vector<std::string> &originalNames,
                            const std::vector<std::pair<std::string, std::string>> &subs, const std::string &name) {
    std::string was;
    for (const auto &orig : originalNames) {
      std::string now = orig;
      for (const auto &[from, to] : subs)
        if (now == from) now = to;
      if (now == name && orig != name) was += (was.empty() ? "" : ", ") + orig;
    }
    return was;
  }

  std::string wasLocked(const std::string &name) const { return wasFor(originalNames_, subs_, name); }

  // The panel's Substitute view. Returns false if `key` isn't one of its keys.
  bool onSubstituteLocked(std::string_view key, std::string_view value) {
    if (key == "substitute") {
      const size_t gt = value.find('>');
      if (gt != std::string_view::npos) addSubLocked(std::string(value.substr(0, gt)), std::string(value.substr(gt + 1)));
    } else if (key == "sub_held") {
      if (!easyPlaceOk_) {
        panel_.toast("Use held block needs Easy Place's hooks, which did not load");
        return true;
      }
      panel_.toast("Tap any block while holding the replacement");
      easyplace::captureHeldOnce([this, from = std::string(value)](const std::string &item) {
        std::lock_guard lock(mu_);
        logMessage(ctx_->logger(), 'I', "BE-Matica: held block for {}: '{}'", from, item);
        if (item.empty()) return panel_.toast("Your hand was empty: nothing substituted");
        addSubLocked(from, item);
      });
    } else if (key == "sub_undo") {
      for (auto it = subs_.rbegin(); it != subs_.rend(); ++it)
        if (it->second == value) {
          logMessage(ctx_->logger(), 'I', "BE-Matica: undo substitute {} -> {}", it->first, it->second);
          subs_.erase(std::next(it).base());
          break;
        }
      resubLocked();
    } else {
      return false;
    }
    return true;
  }

  // Rebuilds the settings page (the file list and material list change at runtime) and the overlay.
  void publishLocked(bool pushLauncher = true) {
    syncLayerLocked();
    using N = mm::ConfigNodeV2;
    using T = mm::ConfigControlTypeV2;
    mm::ConfigSchemaBuilder schema;
    schema.category("main", "BE-Matica").defaultCategory("main");
    if (hologramOk_ && easyPlaceOk_) schema.category("easyplace", "Easy Place");
    if (!loadedName_.empty()) {
      if (hologramOk_) schema.category("place", "Placement & Layers");
      schema.category("materials", "Materials");
    }
    if (hologramOk_) schema.category("capture", "Capture");
    schema.category("settings", "Settings");
    schema.category("help", "Help");

    if (oreui::available())
      schema.node(N{.id = "oreui_open", .key = "oreui_open", .category = "main", .title = "Open Ore UI menu",
                    .description = "This menu as a Minecraft screen (LeviDDUI).", .type = T::Button});
    schema.node(N{.id = "import", .key = "import", .category = "main", .title = "Import structure",
                  .description = "Pick a .mcstructure file, or a Java .litematic to convert, from your phone.", .type = T::Button});

    addMapArtNodes(schema);

    N file{.id = "file", .key = "file", .category = "main", .title = "Structure", .type = T::Choice,
           .choiceStyle = mm::ConfigChoiceStyleV2::Dropdown, .currentValue = loadedName_, .hasCurrentValue = true};
    for (const auto &f : files_) file.options.push_back({.value = f, .label = f});
    if (files_.empty()) file.description = "Import a structure to get started.";
    schema.node(std::move(file));
    schema.node(N{.id = "folder", .key = "folder", .category = "main", .title = "Schematics folder",
                  .description = "Also list every .mcstructure and .litematic in this folder and its subfolders. "
                                 "Folders outside the launcher's own need All files access for LeviLauncher.",
                  .type = T::Text, .currentValue = folderDir_.string(), .hasCurrentValue = true});
    schema.node(N{.id = "folder_download", .key = "folder_download", .category = "main", .title = "Use Download folder",
                  .description = "Pull all schematics from /sdcard/Download.", .type = T::Button});

    N style{.id = "panelstyle", .key = "panelstyle", .category = "main", .title = "Panel style",
            .description = "Ore UI: the dark look of the game's new menus. Minecraft: the classic grey boxes. Flat: plain dark.",
            .type = T::Choice, .choiceStyle = mm::ConfigChoiceStyleV2::Segmented, .defaultValue = "oreui",
            .currentValue = kPanelStyles[panelStyle_], .hasCurrentValue = true};
    style.options.push_back({.value = "oreui", .label = "Ore UI"});
    style.options.push_back({.value = "minecraft", .label = "Minecraft"});
    style.options.push_back({.value = "flat", .label = "Flat"});
    schema.node(std::move(style));
    if (hologramOk_) {
      schema.node(N{.id = "hologram", .key = "hologram", .category = "main", .title = "Show hologram",
                    .type = T::Toggle, .defaultValue = "true", .currentValue = hologramOn_ ? "true" : "false",
                    .hasCurrentValue = true});
      schema.node(N{.id = "textured", .key = "textured", .category = "main", .title = "Real block textures (experimental)",
                    .description = "Draw the ghost blocks (up to 96 blocks away) with the game's own models and "
                                   "textures. Turn off if anything looks wrong.",
                    .type = T::Toggle, .defaultValue = "false", .currentValue = texturedOn_ ? "true" : "false",
                    .hasCurrentValue = true});
      if (easyPlaceOk_) {
        schema.node(N{.id = "easyplace", .key = "easyplace", .category = "easyplace", .title = "Easy Place",
                      .description = "Tap where a ghost block is to place it there. Only the right block is "
                                     "placed: hold it in your hand.",
                      .type = T::Toggle, .defaultValue = "false", .currentValue = easyPlaceOn_ ? "true" : "false",
                      .hasCurrentValue = true});
        schema.node(N{.id = "airplace", .key = "airplace", .category = "easyplace", .title = "Air build",
                      .description = "Place ghost blocks in mid-air, even with nothing next to them.",
                      .type = T::Toggle, .defaultValue = "true", .currentValue = airPlaceOn_ ? "true" : "false",
                      .hasCurrentValue = true});
        schema.node(N{.id = "autoselect", .key = "autoselect", .category = "easyplace", .title = "Auto-select block",
                      .description = "Select or pick the block a ghost block needs into an empty hotbar slot.",
                      .type = T::Toggle, .defaultValue = "true", .currentValue = autoSelectOn_ ? "true" : "false",
                      .hasCurrentValue = true});
        schema.node(N{.id = "printer", .key = "printer", .category = "easyplace", .title = "Printer",
                      .description = "Hold the place button: the nearest ghost blocks in reach get filled with blocks "
                                     "from your hand or hotbar, wherever you aim. Singleplayer and your own worlds only.",
                      .type = T::Toggle, .defaultValue = "false", .currentValue = printerOn_ ? "true" : "false",
                      .hasCurrentValue = true});
        schema.node(N{.id = "printer_servers", .key = "printer_servers", .category = "easyplace",
                      .title = "Printer on servers",
                      .description = "Also run the Printer on servers. Only on servers without anti-cheat, where "
                                     "printing is allowed: anti-cheat servers can kick or ban you for it.",
                      .type = T::Toggle, .defaultValue = "false", .currentValue = printerServersOn_ ? "true" : "false",
                      .hasCurrentValue = true});
        schema.node(N{.id = "paste", .key = "paste", .category = "easyplace", .title = "Paste structure",
                      .description = "Creative, singleplayer or your own world: sets every block of the hologram "
                                     "in the world at once. Cannot be undone.",
                      .type = T::Button});
        schema.node(N{.id = "easyplace_help", .category = "easyplace", .title = "How it works",
                      .description = "Aim at a ghost block, or through it at the ground behind, and tap to place. "
                                     "Taps outside the hologram place blocks normally.\n"
                                     "Holding the wrong block shows which one to hold instead.\n"
                                     "With Placement & Layers set to One layer, the next layer starts by itself "
                                     "when one is finished.",
                      .type = T::Info});
      }
      schema.node(N{.id = "move", .key = "move", .category = "main", .title = "Move hologram to me",
                    .description = "Puts the structure's corner where you stand.", .type = T::Button});
      schema.node(N{.id = "opacity", .key = "opacity", .category = "main", .title = "Hologram opacity",
                    .type = T::SliderInt, .defaultValue = "45", .currentValue = std::to_string(opacity_),
                    .hasCurrentValue = true, .minValue = "10", .maxValue = "100", .step = "5", .unit = "%"});
      schema.node(N{.id = "outlines", .key = "outlines", .category = "main", .title = "Block outlines",
                    .description = "Light blue edges on every ghost block.", .type = T::Toggle, .defaultValue = "true",
                    .currentValue = outlinesOn_ ? "true" : "false", .hasCurrentValue = true});
      schema.node(N{.id = "fill", .key = "fill", .category = "main", .title = "Tinted fill",
                    .description = "Coloured see-through faces. Turn off for outlines only.", .type = T::Toggle,
                    .defaultValue = "true", .currentValue = fillOn_ ? "true" : "false", .hasCurrentValue = true});
      schema.node(N{.id = "verify", .key = "verify", .category = "main", .title = "Build verifier",
                    .description = "Marks built blocks that differ from the structure: red = wrong block, yellow = wrong "
                                   "orientation, magenta = a block where the structure wants air. Only shown layers are checked.",
                    .type = T::Toggle, .defaultValue = "true", .currentValue = verify_.on ? "true" : "false", .hasCurrentValue = true});
      if (verify_.on) {
        for (const auto &[key, title, value] :
             {std::tuple{"verify_wrong", "Wrong block", verify_.wrongBlock},
              std::tuple{"verify_orient", "Wrong orientation", verify_.wrongOrientation},
              std::tuple{"verify_extra", "Extra block", verify_.extra},
              std::tuple{"verify_progress", "Progress line", verify_.progressLine}})
          schema.node(N{.id = key, .key = key, .category = "main", .title = std::string("Verifier: ") + title,
                        .description = "Marker and count line in the panel.", .type = T::Toggle, .defaultValue = "true",
                        .currentValue = value ? "true" : "false", .hasCurrentValue = true});
        schema.node(N{.id = "verify_fill", .key = "verify_fill", .category = "main", .title = "Marker fill opacity",
                      .type = T::SliderInt, .defaultValue = "30", .currentValue = std::to_string(verify_.fillOpacity),
                      .hasCurrentValue = true, .minValue = "0", .maxValue = "100", .step = "5", .unit = "%"});
        schema.node(N{.id = "verify_outline", .key = "verify_outline", .category = "main", .title = "Marker outline opacity",
                      .type = T::SliderInt, .defaultValue = "100", .currentValue = std::to_string(verify_.outlineOpacity),
                      .hasCurrentValue = true, .minValue = "0", .maxValue = "100", .step = "5", .unit = "%"});
      }
      if (!loadedName_.empty()) addPlacementNodes(schema);
    }
    schema.node(N{.id = "refresh", .key = "refresh", .category = "main", .title = "Refresh list",
                  .description = "Rescan " + structuresDir_.string().substr(8) +
                                 (folderDir_.empty() ? "" : " and " + folderDir_.string()),
                  .type = T::Button});
    if (!status_.empty())
      schema.node(N{.id = "status", .category = "main", .title = status_, .type = T::Info});

    if (!loadedName_.empty()) {
      size_t total = 0;
      for (const auto &m : materials_) total += m.count;
      schema.node(N{.id = "materials", .category = "materials",
                    .title = loadedName_ + "  (" + (loaded_ ? sizeText(*loaded_) : "0 x 0 x 0") + ", " +
                             std::to_string(total) + " blocks)",
                    .section = "Materials", .type = T::Info});
      // One row per block: the launcher caps a single description at 1024 characters, and it stays under
      // its 512-node limit with room for the controls above.
      constexpr size_t kMaxRows = 400;
      for (size_t k = 0; k < materials_.size() && k < kMaxRows; ++k)
        schema.node(N{.id = "m" + std::to_string(k), .category = "materials",
                      .title = std::to_string(materials_[k].count) + "   " + materials_[k].name,
                      .description = materials_[k].was.empty() ? "" : "Substituted for " + materials_[k].was,
                      .section = "Materials", .type = T::Info});
    }

    if (hologramOk_) addCaptureNodesLocked(schema);
    addSettingsNodesLocked(schema);
    addHelpNodes(schema);

    std::string next = schema.toJson();
    if (next != schemaJson_) {
      schemaJson_ = std::move(next);
      if (pushLauncher) {
        publishing_ = true;
        if (!mm::setConfigSchemaJson(kModule, schemaJson_)) logMessage(ctx_->logger(), 'W', "BE-Matica: settings page rejected");
        publishing_ = false;
      }
      oreui::refresh(schemaJson_);
    }
    syncPanelLocked();
  }

  void addPlacementNodes(mm::ConfigSchemaBuilder &schema) {
    using N = mm::ConfigNodeV2;
    using T = mm::ConfigControlTypeV2;
    // Same controls and directions as the panel's Move tab: the D-pad, the Y pair, then rotate and mirror.
    static constexpr const char *kMoves[][3] = {
        {"forward", "\u25B2  Forward", "D-pad (follows your view)"}, {"left", "\u25C0  Left", "D-pad (follows your view)"},
        {"right", "\u25B6  Right", "D-pad (follows your view)"},     {"back", "\u25BC  Back", "D-pad (follows your view)"},
        {"up", "\u25B2  Raise  (+Y)", "Height (Y)"},            {"down", "\u25BC  Lower  (-Y)", "Height (Y)"},
        {"rotate", "Rotate +90\u00B0", "Turn"},                 {"mirror", "Mirror", "Turn"}};
    for (const auto &m : kMoves)
      schema.node(N{.id = m[0], .key = m[0], .category = "place", .title = m[1], .section = m[2],
                    .type = T::Button, .disabled = locked_});

    const char *mode = view_.layers == View::Layers::Single ? "single"
                       : view_.layers == View::Layers::UpTo ? "upto"
                                                            : "all";
    N layers{.id = "layers", .key = "layers", .category = "place", .title = "Show", .section = "Layers",
             .type = T::Choice, .choiceStyle = mm::ConfigChoiceStyleV2::Segmented, .defaultValue = "all",
             .currentValue = mode, .hasCurrentValue = true};
    layers.options = {{.value = "all", .label = "All"}, {.value = "single", .label = "One layer"},
                      {.value = "upto", .label = "Up to layer"}};
    schema.node(std::move(layers));
    schema.node(N{.id = "layer", .key = "layer", .category = "place", .title = "Layer", .section = "Layers",
                  .type = T::SliderInt, .defaultValue = "1", .currentValue = std::to_string(view_.layer + 1),
                  .hasCurrentValue = true, .minValue = "1", .maxValue = std::to_string(loaded_ ? loaded_->size[1] : 1),
                  .step = "1"});
    schema.node(N{.id = "layer_up", .key = "layer_up", .category = "place", .title = "Layer up",
                  .section = "Layers", .type = T::Button});
    schema.node(N{.id = "layer_down", .key = "layer_down", .category = "place", .title = "Layer down",
                  .section = "Layers", .type = T::Button});
  }

  static constexpr const char *kPanelStyles[] = {"flat", "minecraft", "oreui"};
  int panelStyle_ = 2;  // index into kPanelStyles; Ore UI for new installs

  void applyPanelStyle() {
    skin::setEnabled(panelStyle_ != 0);
    skin::setStyle(panelStyle_ == 2 ? skin::Style::OreUi : skin::Style::Classic);
  }

  void applyVerify() {
    hologram::setVerify(verify_);
    panel_.setVerifyLines(verify_);
  }

  // The launcher doesn't restore toggle values between launches, so BE-Matica keeps its own.
  fs::path settingsFile() const { return structuresDir_.parent_path() / "settings.txt"; }

  void loadSettings() {
    std::ifstream in(settingsFile());
    for (std::string key, value; std::getline(in, key, '=') && std::getline(in, value);) {
      if (!value.empty() && value.back() == '\r') value.pop_back();
      if (key == "easyplace") easyPlaceOn_ = oreui::parseBool(value);
      else if (key == "airplace") airPlaceOn_ = oreui::parseBool(value);
      else if (key == "autoselect") autoSelectOn_ = oreui::parseBool(value);
      else if (key == "hologram") hologramOn_ = oreui::parseBool(value);
      else if (key == "textured") texturedOn_ = oreui::parseBool(value);
      else if (key == "mcstyle") panelStyle_ = oreui::parseBool(value) ? 1 : 0;  // before "panelstyle" existed
      else if (key == "panelstyle") {
        if (const auto st = oreui::parsePanelStyle(value)) panelStyle_ = *st;
      }
      else if (key == "printer") printerOn_ = oreui::parseBool(value);
      else if (key == "printer_servers") printerServersOn_ = oreui::parseBool(value);
      else if (key == "outlines") outlinesOn_ = oreui::parseBool(value);
      else if (key == "fill") fillOn_ = oreui::parseBool(value);
      else if (key == "opacity") opacity_ = std::clamp(std::atoi(value.c_str()), 10, 100);
      else if (key == "verify") verify_.on = oreui::parseBool(value);
      else if (key == "verify_progress") verify_.progressLine = oreui::parseBool(value);
      else if (key == "verify_wrong") verify_.wrongBlock = oreui::parseBool(value);
      else if (key == "verify_orient") verify_.wrongOrientation = oreui::parseBool(value);
      else if (key == "verify_extra") verify_.extra = oreui::parseBool(value);
      else if (key == "verify_fill") verify_.fillOpacity = std::clamp(std::atoi(value.c_str()), 0, 100);
      else if (key == "verify_outline") verify_.outlineOpacity = std::clamp(std::atoi(value.c_str()), 0, 100);
      else if (key == "structure") savedName_ = value;
      else if (key == "folder" && !value.empty()) folderDir_ = value;  // set in game; overrides the launcher setting
      else if (key == "origin") haveOrigin_ = std::sscanf(value.c_str(), "%d,%d,%d", &origin_[0], &origin_[1], &origin_[2]) == 3;
      else if (key == "rotation") savedView_.rotation = std::clamp(std::atoi(value.c_str()), 0, 3);
      else if (key == "mirror") savedView_.mirror = oreui::parseBool(value);
      else if (key == "layers") savedView_.layers = static_cast<View::Layers>(std::clamp(std::atoi(value.c_str()), 0, 2));
      else if (key == "layer") savedView_.layer = std::max(0, std::atoi(value.c_str()));
      else if (key == "scope") scopeVisible_ = oreui::parseBool(value);
      else if (key == "locked") locked_ = oreui::parseBool(value);
      else if (key == "autolock") autoLockOn_ = oreui::parseBool(value);
      else if (key == "autolock_pct") autoLockPct_ = std::clamp(std::atoi(value.c_str()), 1, 100);
      else if (key == "remember") rememberOn_ = oreui::parseBool(value);
      else if (key == "lookat") lookOn_ = oreui::parseBool(value);
      else if (key == "helplang") helpLang_ = value == "en" || value == "es" || value == "pt" ? value : "auto";
      else if (key == "subs")
        for (size_t start = 0; start < value.size();) {
          const size_t end = std::min(value.find(';', start), value.size()), gt = value.find('>', start);
          if (gt < end) subs_.emplace_back(value.substr(start, gt - start), value.substr(gt + 1, end - gt - 1));
          start = end + 1;
        }
    }
  }

  void saveSettingsLocked() {
    std::ofstream(settingsFile()) << "easyplace=" << easyPlaceOn_ << "\nairplace=" << airPlaceOn_ << "\nautoselect=" << autoSelectOn_ << "\nhologram=" << hologramOn_ << "\ntextured=" << texturedOn_ << "\npanelstyle=" << panelStyle_ << "\nprinter=" << printerOn_ << "\nprinter_servers=" << printerServersOn_
                                  << "\noutlines=" << outlinesOn_ << "\nfill=" << fillOn_ << "\nopacity=" << opacity_ << "\nverify=" << verify_.on
                                  << "\nverify_progress=" << verify_.progressLine << "\nverify_wrong=" << verify_.wrongBlock
                                  << "\nverify_orient=" << verify_.wrongOrientation << "\nverify_extra=" << verify_.extra
                                  << "\nverify_fill=" << verify_.fillOpacity << "\nverify_outline=" << verify_.outlineOpacity << "\n"
                                  << "folder=" << folderDir_.string() << "\nstructure=" << loadedName_ << "\norigin=" << origin_[0] << ',' << origin_[1] << ','
                                  << origin_[2] << "\nrotation=" << view_.rotation << "\nmirror=" << view_.mirror
                                  << "\nlayers=" << static_cast<int>(view_.layers) << "\nlayer=" << view_.layer << "\nscope=" << scopeVisible_
                                  << "\nlocked=" << locked_ << "\nautolock=" << autoLockOn_
                                  << "\nautolock_pct=" << autoLockPct_ << "\nremember=" << rememberOn_
                                  << "\nlookat=" << lookOn_ << "\nhelplang=" << helpLang_ << "\nsubs=";
    std::ofstream(settingsFile(), std::ios::app) << [&] {
      std::string out;
      for (const auto &[from, to] : subs_) out += (out.empty() ? "" : ";") + from + ">" + to;
      return out + "\n";
    }();
  }

  void syncPanelLocked() { panel_.setVisible(controls_); }

  // The look-at card reads the block under the crosshair only while it is on and BE-Matica is enabled.
  void applyLookLocked() {
    if (lookOn_ && enabled_) {
      hologram::setLookListener([this](const hologram::LookInfo &info) { waila_.update(info); });
    } else {
      hologram::setLookListener(nullptr);
      waila_.update({});
    }
  }

  pl::mod::ModContext *ctx_ = nullptr;
  std::string logStatus_;
  MaterialsPanel panel_;
  LookCard waila_;
  bool lookOn_ = true;
  std::string helpLang_ = "auto";  // auto | en | es | pt
  std::string unsupported_;  // set when this Minecraft version has no hologram: the panel says so on every tap
  bool hologramOk_ = false, hologramOn_ = true, texturedOn_ = false, printerOn_ = false, printerServersOn_ = false, outlinesOn_ = true, fillOn_ = true;
  bool easyPlaceOk_ = false, easyPlaceOn_ = false, airPlaceOn_ = true, autoSelectOn_ = true;
  int opacity_ = 45;
  hologram::VerifySettings verify_;
  View view_;
  // Placement kept across launches: the structure's world origin, and the name/view read at start-up.
  std::array<int, 3> origin_{};
  bool haveOrigin_ = false, locked_ = false;
  bool autoLockOn_ = true, rememberOn_ = true;
  int autoLockPct_ = 10;
  int lastPct_ = -1;
  bool originTyped_ = false;  // build progress at the last report, -1 until the structure's first check
  std::string savedName_;
  View savedView_;
  fs::path picturePath_;
  std::string pictureName_;
  mapart::Options mapOptions_;
  bool editPalette_ = false;
  std::thread mapArtWorker_;
  bool creatingMapArt_ = false;
  bool mapArtClosing_ = false;
  std::thread matWorker_;
  std::mutex matMu_;
  std::condition_variable matCv_;
  bool matDirty_ = false;
  bool matStop_ = false;
  uint64_t matGen_ = 0;
  fs::path structuresDir_;
  fs::path folderDir_;  // extra schematics folder (set in game, else the launcher setting); empty for none
  // Recursive: the launcher may call back into onSetting while a settings page is being set.
  std::recursive_mutex mu_;
  bool publishing_ = false;
  bool enabled_ = true;
  bool controls_ = true;
  std::vector<std::string> files_;
  std::vector<fs::path> paths_;
  std::string schemaJson_;  // the last settings page, also the source of the Ore UI menu  // where each of files_ was found (same order)
  std::string status_;
  std::shared_ptr<const Structure> original_;  // the structure as read from its file
  std::shared_ptr<const Structure> loaded_;    // original_ (shared when subs_ is empty) or substituted copy for hologram/Easy Place
  std::vector<std::pair<std::string, std::string>> subs_;  // block -> replacement, without "minecraft:", in order
  std::vector<std::string> originalNames_;  // block names in original_, for "Substituted for ..."
  std::string loadedName_;
  std::vector<Material> materials_;
  bool scopeVisible_ = false;  // the panel's list counts the shown layers only
  std::map<std::string, size_t> inventory_;  // item name -> count, from the render hook
  bool haveInventory_ = false;
  std::array<std::array<std::optional<int>, 3>, 2> capCoord_{};  // the two selection corners, as typed or taken from the world
  std::string captureName_ = "capture";
  bool capturing_ = false;
};

}  // namespace bematica

PL_REGISTER_MOD(bematica::Mod, bematica::Mod::instance())
