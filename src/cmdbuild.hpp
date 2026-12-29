#pragma once

#include "cmdbuild_core.hpp"

#include <array>
#include <functional>
#include <memory>
#include <string>

namespace pl::log {
class Logger;
}

namespace bematica::cmdbuild {

struct PermissionState {
  bool known = false;
  bool cheatsEnabled = false;
  int permLevel = 0;  // 0 = Any, >= 1 = Operator (GameDirectors / Admin / Host / Owner)

  bool allowed() const { return known && cheatsEnabled && permLevel >= 1; }
  std::string missingReason() const;
};

// Resolves command-building game signatures and hooks command output handling on a background thread.
// If any signature is missing on this Minecraft version, command building stays disabled and logged (never crashes).
void installAsync(pl::log::Logger &log, std::function<void(const std::string &)> toast,
                  std::function<void()> onStatusChanged,
                  std::function<void(bool ok, const std::string &error)> done);
void uninstall();
bool installed();

void setOptions(const Options &opt);
Options options();
Progress progress();
PermissionState permissionState();

// Plans the build for the given structure/origin/view and enters Confirming (asks for confirmation with block count
// and target position). Returns false if not allowed (missing cheats/op, disabled, or unavailable) and reports why.
bool prepareBuild(std::shared_ptr<const Structure> structure, std::array<int, 3> origin, const View &view);
bool confirm();
bool pause();
bool resume();
void cancel();
bool retryFailed();

// Clears any pending confirmation if the loaded structure, position, rotation, mirror, or layer view changed.
void invalidatePending();

// Called on the render thread (from hologram's RenderLevel hook) to refresh permissions, send paced commands,
// and recheck placed cells. Cheap no-op when command building is off and idle.
void tickOnRenderThread(void *level, const std::function<bool(int, int, int)> &isAirAt);

}  // namespace bematica::cmdbuild
