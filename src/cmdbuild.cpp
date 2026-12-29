#include "cmdbuild.hpp"

#include "game.hpp"
#include "game_identity.hpp"
#include "hologram.hpp"
#include "session_log.hpp"

#include <fmt/format.h>
#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace bematica::cmdbuild {

std::string PermissionState::missingReason() const {
  if (!known) return "Join a world first (needs cheats and operator permission).";
  if (!cheatsEnabled)
    return "Cheats are disabled in this world. Enable cheats and operator permission to build with commands.";
  if (permLevel < 1) return "Operator permission is required for Command building.";
  return {};
}

namespace {

using namespace game;

struct GameString {
  uint64_t cap = 0;
  uint64_t size = 0;
  const char *data = nullptr;
};
static_assert(sizeof(GameString) == 0x18);

struct CommandOriginDataLayout {
  uint8_t type = 0;  // 0 = Player
  uint8_t pad[7]{};
  uint64_t uuid[2]{};
  GameString requestId{};  // empty short string (all zeros -> no allocation)
  int64_t playerId = 0;
};
static_assert(offsetof(CommandOriginDataLayout, uuid) == 0x08);
static_assert(offsetof(CommandOriginDataLayout, requestId) == 0x18);
static_assert(offsetof(CommandOriginDataLayout, playerId) == 0x30);
static_assert(sizeof(CommandOriginDataLayout) == 0x38);

struct CommandRequestPayloadLayout {
  GameString command{};
  CommandOriginDataLayout origin{};
  int32_t version = off::kCurrentCommandVersion;
  uint8_t internalSource = 0;
  uint8_t pad[3]{};
};
static_assert(offsetof(CommandRequestPayloadLayout, origin) == 0x18);
static_assert(offsetof(CommandRequestPayloadLayout, version) == 0x50);
static_assert(offsetof(CommandRequestPayloadLayout, internalSource) == 0x54);

pl::log::Logger *gLog = nullptr;
std::function<void(const std::string &)> gToast;
std::function<void()> gOnStatus;

CommandPermLevelFn gPermLevel = nullptr;
LevelHasCommandsFn gHasCommands = nullptr;
LevelPacketSenderFn gPacketSender = nullptr;
CommandRequestPacketCtorFn gRequestPktCtor = nullptr;
std::atomic<HandleCommandOutputFn> gHandleOutputOrig{nullptr};
void *gHandleOutputTarget = nullptr;
std::atomic_bool gInstalled{false};
std::atomic_bool gExpectingReply{false};
std::atomic_bool gEnabledFlag{false};

std::mutex gMu;
Runner gRunner;
PermissionState gPerm;
int64_t gLastPermPollMs = 0;
int64_t gLastUiPushMs = 0;
State gLastUiState = State::Idle;
bool gStatusDirty = false;
std::string gPendingToast;

struct RecheckBox {
  std::array<int, 3> minPos{};
  std::array<int, 3> maxPos{};
  int64_t dueAtMs = 0;
  size_t cursor = 0;
};
std::deque<RecheckBox> gRecheck;
constexpr int64_t kRecheckDelayMs = 250;
constexpr size_t kRecheckCellsPerFrame = 256;
constexpr size_t kMaxRecheckBoxes = 512;

bool readGameString(const void *addr, std::string &out) {
  out.clear();
  unsigned char raw[24]{};
  if (!addr || !readGameMemory(addr, raw, sizeof(raw))) return false;
  if ((raw[0] & 1u) == 0) {
    const size_t len = raw[0] >> 1;
    if (len > 22) return false;
    out.assign(reinterpret_cast<const char *>(raw + 1), len);
    return true;
  }
  uint64_t len = 0;
  const char *ptr = nullptr;
  std::memcpy(&len, raw + 8, sizeof(len));
  std::memcpy(&ptr, raw + 16, sizeof(ptr));
  if (!ptr || len > 4096) return false;
  const size_t take = std::min<size_t>(static_cast<size_t>(len), 192);
  out.resize(take);
  if (take > 0 && !readGameMemory(ptr, out.data(), take)) {
    out.clear();
    return false;
  }
  return true;
}

void queueRecheckLocked(const CommandOp &op, int64_t nowMs) {
  if (gRecheck.size() >= kMaxRecheckBoxes) gRecheck.pop_front();
  gRecheck.push_back({op.minPos, op.maxPos, nowMs + kRecheckDelayMs, 0});
}

void drainRecheck(int64_t nowMs) {
  std::vector<std::array<int, 3>> cells;
  {
    std::lock_guard lock(gMu);
    while (!gRecheck.empty() && cells.size() < kRecheckCellsPerFrame) {
      RecheckBox &box = gRecheck.front();
      if (nowMs < box.dueAtMs) break;
      const int sx = box.maxPos[0] - box.minPos[0] + 1;
      const int sy = box.maxPos[1] - box.minPos[1] + 1;
      const int sz = box.maxPos[2] - box.minPos[2] + 1;
      const size_t total = static_cast<size_t>(sx) * static_cast<size_t>(sy) * static_cast<size_t>(sz);
      while (box.cursor < total && cells.size() < kRecheckCellsPerFrame) {
        const size_t i = box.cursor++;
        const int x = box.minPos[0] + static_cast<int>(i % static_cast<size_t>(sx));
        const int z = box.minPos[2] + static_cast<int>((i / static_cast<size_t>(sx)) % static_cast<size_t>(sz));
        const int y = box.minPos[1] + static_cast<int>(i / (static_cast<size_t>(sx) * static_cast<size_t>(sz)));
        cells.push_back({x, y, z});
      }
      if (box.cursor >= total) gRecheck.pop_front();
    }
  }
  for (const auto &c : cells) hologram::checkPlaced(c[0], c[1], c[2]);
}

void flushNotifications(int64_t nowMs, bool forceUi = false) {
  std::string toast;
  bool notifyUi = false;
  {
    std::lock_guard lock(gMu);
    if (!gPendingToast.empty()) toast = std::move(gPendingToast), gPendingToast.clear();
    const State st = gRunner.state();
    if (gStatusDirty && (forceUi || st != gLastUiState || nowMs - gLastUiPushMs >= 500)) {
      gStatusDirty = false;
      gLastUiState = st;
      gLastUiPushMs = nowMs;
      notifyUi = true;
    }
  }
  if (!toast.empty() && gToast) gToast(toast);
  if (notifyUi && gOnStatus) gOnStatus();
}

void handleCommandOutputDetour(void *commands, const void *origin, const void *output) {
  HandleCommandOutputFn orig;
  while (!(orig = gHandleOutputOrig.load(std::memory_order_acquire))) std::this_thread::yield();

  if (gExpectingReply.load(std::memory_order_acquire) && origin && output) {
    uint64_t uuid[2]{};
    if (readGameMemory(static_cast<const char *>(origin) + off::CommandOrigin_uuid, uuid, sizeof(uuid)) &&
        uuid[0] == kMagicUuidLo) {
      int32_t successCount = 0;
      readGameMemory(static_cast<const char *>(output) + off::CommandOutput_successCount, &successCount,
                     sizeof(successCount));
      uintptr_t msgBegin = 0, msgEnd = 0;
      std::vector<OutputMsg> msgs;
      if (readGameMemory(static_cast<const char *>(output) + off::CommandOutput_messages, &msgBegin, sizeof(msgBegin)) &&
          readGameMemory(static_cast<const char *>(output) + off::CommandOutput_messages + 8, &msgEnd, sizeof(msgEnd)) &&
          msgBegin && msgEnd >= msgBegin && ((msgEnd - msgBegin) % off::CommandOutputMessage_size) == 0) {
        const size_t count = std::min<size_t>((msgEnd - msgBegin) / off::CommandOutputMessage_size, 16);
        msgs.reserve(count);
        for (size_t i = 0; i < count; ++i) {
          const char *entry = reinterpret_cast<const char *>(msgBegin + i * off::CommandOutputMessage_size);
          uint32_t type = 0;
          std::string id;
          if (readGameMemory(entry + off::CommandOutputMessage_type, &type, sizeof(type))) {
            readGameString(entry + off::CommandOutputMessage_id, id);
            msgs.push_back({type != 0, std::move(id)});
          }
        }
      }

      const Reply reply = classifyOutput(successCount, msgs);
      const int64_t now = steadyMs();
      std::string logLine;
      char logLevel = 'I';
      {
        std::lock_guard lock(gMu);
        CommandOp completed{};
        const State before = gRunner.state();
        if (gRunner.onReply(uuid[0], uuid[1], reply, &completed)) {
          gExpectingReply.store(gRunner.expectsReply(), std::memory_order_release);
          if (reply.kind == ReplyKind::Succeeded) {
            queueRecheckLocked(completed, now);
          } else if (reply.kind == ReplyKind::Refused) {
            const Progress p = gRunner.progress();
            gPendingToast = p.message;
            logLine = p.message;
            logLevel = 'W';
          } else {
            logLine = "Command failed (" + reply.detail + "); kept for retry";
            logLevel = 'W';
          }
          if (gRunner.state() == State::Done && before != State::Done) {
            const Progress p = gRunner.progress();
            gPendingToast = p.message;
            logLine = p.message;
          }
          gStatusDirty = true;
        }
      }
      if (!logLine.empty() && gLog) logMessage(*gLog, logLevel, "BE-Matica CmdBuild: {}", logLine);
    }
  }
  orig(commands, origin, output);
}

bool sendCommandPacket(void *level, const SendRequest &req) {
  if (!level || !gPacketSender || !gRequestPktCtor) return false;
  void *sender = gPacketSender(level);
  if (!sender) return false;
  const char *vtable = nullptr;
  PacketSendToServerFn sendFn = nullptr;
  if (!readGameMemory(sender, &vtable, sizeof(vtable)) || !vtable ||
      !readGameMemory(vtable + off::PacketSender_vtSendToServer, &sendFn, sizeof(sendFn)) || !sendFn)
    return false;

  CommandRequestPayloadLayout payload{};
  // Long-mode libc++ SSO pointing directly at req.command's buffer (sendToServer only reads it synchronously).
  payload.command.cap = (req.command.size() + 1) | 1ULL;
  payload.command.size = req.command.size();
  payload.command.data = req.command.c_str();
  payload.origin.type = 0;  // Player
  payload.origin.uuid[0] = req.uuidLo;
  payload.origin.uuid[1] = req.uuidHi;
  payload.version = off::kCurrentCommandVersion;
  payload.internalSource = 0;

  alignas(16) uint8_t pktBuf[0xC0]{};
  gRequestPktCtor(pktBuf, &payload);
  sendFn(sender, pktBuf);
  // Zero mCommand so nothing ever frees req.command's buffer via the game's allocator.
  std::memset(pktBuf + 0x30, 0, sizeof(GameString));
  return true;
}

PermissionState readPermissions(void *level) {
  PermissionState ps{};
  if (!level || !gHasCommands || !gPermLevel) return ps;
  const char *vtable = nullptr;
  GetPrimaryLocalPlayerFn getLocal = nullptr;
  if (!readGameMemory(level, &vtable, sizeof(vtable)) || !vtable ||
      !readGameMemory(vtable + off::Level_vtGetPrimaryLocalPlayer, &getLocal, sizeof(getLocal)) || !getLocal)
    return ps;
  void *player = getLocal(level);
  if (!player) return ps;
  ps.cheatsEnabled = gHasCommands(level);
  ps.permLevel = static_cast<int>(gPermLevel(player));
  ps.known = true;
  return ps;
}

bool install(pl::log::Logger &log, std::string &error) {
  gLog = &log;
  struct Want {
    const char *name, *sig;
    void **out;
    uintptr_t offset = 0;
    const char *tail = "";  // "" disables tail fallback; nullptr auto-strips first 16 bytes
  };
  void *handleOutput = nullptr;
  const Want wants[] = {
      {"PlayerCommandPermissionLevel", sig::PlayerCommandPermissionLevel, reinterpret_cast<void **>(&gPermLevel),
       sig::PlayerCommandPermissionLevelOffset, ""},
      {"LevelHasCommandsEnabled", sig::LevelHasCommandsEnabled, reinterpret_cast<void **>(&gHasCommands), 0, ""},
      {"LevelGetPacketSender", sig::LevelGetPacketSender, reinterpret_cast<void **>(&gPacketSender), 0, ""},
      {"CommandRequestPacketCtor", sig::CommandRequestPacketCtor, reinterpret_cast<void **>(&gRequestPktCtor), 0, ""},
      {"HandleCommandOutput", sig::HandleCommandOutput, &handleOutput, 0, nullptr},
  };

  std::vector<SigTarget> targets;
  targets.reserve(std::size(wants));
  for (const auto &w : wants) targets.push_back({w.name, w.sig, w.tail, 16});
  std::vector<std::string> fellBack;
  const auto found = resolveWithPrologueFallback(
      targets, [](std::string_view sig) { return pl::memory::resolveSignature(sig, "libminecraftpe.so"); },
      &fellBack);
  for (const std::string &name : fellBack)
    logMessage(log, 'I', "BE-Matica CmdBuild: {} was already hooked, resolved via prologue-free tail", name);

  for (const auto &w : wants) {
    const auto it = found.find(w.sig);
    const uintptr_t addr = it == found.end() ? 0 : it->second;
    if (!addr) {
      error = std::string("game function not found: ") + w.name;
      logMessage(log, 'W', "BE-Matica CmdBuild: {} not found, command building disabled", w.name);
      return false;
    }
    *w.out = reinterpret_cast<void *>(addr + w.offset);
    logMessage(log, 'I', "BE-Matica CmdBuild: {} at {:#x}", w.name, addr + w.offset);
  }

  if (pl::memory::hook(handleOutput, reinterpret_cast<void *>(&handleCommandOutputDetour), reinterpret_cast<void **>(&gHandleOutputOrig)) != 0) {
    error = "could not hook command output handler";
    logMessage(log, 'W', "BE-Matica CmdBuild: {}, command building disabled", error);
    return false;
  }
  gHandleOutputTarget = handleOutput;
  gInstalled.store(true, std::memory_order_release);
  return true;
}

}  // namespace

void installAsync(pl::log::Logger &log, std::function<void(const std::string &)> toast,
                  std::function<void()> onStatusChanged, std::function<void(bool, const std::string &)> done) {
  gToast = std::move(toast);
  gOnStatus = std::move(onStatusChanged);
  std::thread([&log, done = std::move(done)] {
    std::string error;
    const bool ok = install(log, error);
    done(ok, error);
  }).detach();
}

void uninstall() {
  gInstalled.store(false, std::memory_order_release);
  gExpectingReply.store(false, std::memory_order_release);
  {
    std::lock_guard lock(gMu);
    gRunner.reset();
    gRecheck.clear();
  }
  if (gHandleOutputTarget)
    pl::memory::unhook(gHandleOutputTarget, reinterpret_cast<void *>(&handleCommandOutputDetour));
  gHandleOutputTarget = nullptr;
  gHandleOutputOrig.store(nullptr, std::memory_order_release);
}

bool installed() { return gInstalled.load(std::memory_order_acquire); }

void setOptions(const Options &opt) {
  gEnabledFlag.store(opt.enabled, std::memory_order_relaxed);
  bool cancelled = false;
  {
    std::lock_guard lock(gMu);
    gRunner.setOptions(opt);
    if (!opt.enabled && gRunner.state() != State::Idle) {
      gRunner.cancel();
      gExpectingReply.store(false, std::memory_order_release);
      cancelled = true;
    }
  }
  if (cancelled && gOnStatus) gOnStatus();
}

Options options() {
  std::lock_guard lock(gMu);
  return gRunner.options();
}

Progress progress() {
  std::lock_guard lock(gMu);
  return gRunner.progress();
}

PermissionState permissionState() {
  std::lock_guard lock(gMu);
  return gPerm;
}

bool prepareBuild(std::shared_ptr<const Structure> structure, std::array<int, 3> origin, const View &view) {
  if (!installed()) {
    if (gToast) gToast("Command building is unavailable on this Minecraft version");
    return false;
  }
  Options opt;
  PermissionState perm;
  {
    std::lock_guard lock(gMu);
    opt = gRunner.options();
    perm = gPerm;
  }
  if (!opt.enabled) {
    if (gToast) gToast("Enable Command building first");
    return false;
  }
  if (!structure) {
    if (gToast) gToast("Load a structure first");
    return false;
  }
  if (!perm.allowed()) {
    const std::string why = perm.missingReason();
    if (gLog) logMessage(*gLog, 'W', "BE-Matica CmdBuild: blocked — {}", why);
    if (gToast) gToast(why);
    if (gOnStatus) gOnStatus();
    return false;
  }
  const auto placed = opt.skipCorrect ? hologram::placedCells() : std::unordered_set<uint64_t>{};
  Plan plan = buildPlan(*structure, origin, view, opt, opt.skipCorrect ? &placed : nullptr);
  std::string msg;
  {
    std::lock_guard lock(gMu);
    gRunner.prepare(std::move(plan));
    gExpectingReply.store(false, std::memory_order_release);
    msg = gRunner.progress().message;
    gLastUiState = gRunner.state();
    gStatusDirty = false;
  }
  if (gLog) logMessage(*gLog, 'I', "BE-Matica CmdBuild: {}", msg);
  if (gToast) gToast(msg);
  if (gOnStatus) gOnStatus();
  return true;
}

bool confirm() {
  if (!installed()) return false;
  std::string msg;
  bool ok = false;
  {
    std::lock_guard lock(gMu);
    if (!gRunner.options().enabled) {
      msg = "Enable Command building first";
    } else if (!gPerm.allowed()) {
      msg = gPerm.missingReason();
      gRunner.cancel();
    } else if (gRunner.confirm()) {
      ok = true;
      msg = "Command build started";
    }
    gLastUiState = gRunner.state();
    gStatusDirty = false;
  }
  if (!msg.empty()) {
    if (gLog) logMessage(*gLog, ok ? 'I' : 'W', "BE-Matica CmdBuild: {}", msg);
    if (gToast) gToast(msg);
  }
  if (gOnStatus) gOnStatus();
  return ok;
}

bool pause() {
  bool ok = false;
  {
    std::lock_guard lock(gMu);
    ok = gRunner.pause();
    gLastUiState = gRunner.state();
  }
  if (ok) {
    if (gToast) gToast("Command build paused");
    if (gOnStatus) gOnStatus();
  }
  return ok;
}

bool resume() {
  if (!installed()) return false;
  std::string msg;
  bool ok = false;
  {
    std::lock_guard lock(gMu);
    if (!gPerm.allowed()) {
      msg = gPerm.missingReason();
    } else if (gRunner.resume()) {
      ok = true;
      msg = "Command build resumed";
    }
    gLastUiState = gRunner.state();
  }
  if (!msg.empty() && gToast) gToast(msg);
  if (gOnStatus) gOnStatus();
  return ok;
}

void cancel() {
  {
    std::lock_guard lock(gMu);
    gRunner.cancel();
    gExpectingReply.store(false, std::memory_order_release);
    gRecheck.clear();
    gLastUiState = gRunner.state();
  }
  if (gToast) gToast("Command build cancelled");
  if (gOnStatus) gOnStatus();
}

bool retryFailed() {
  if (!installed()) return false;
  std::string msg;
  bool ok = false;
  {
    std::lock_guard lock(gMu);
    if (!gPerm.allowed()) {
      msg = gPerm.missingReason();
    } else if (gRunner.retryFailed()) {
      ok = true;
      msg = "Retrying " + std::to_string(gRunner.progress().totalCmds) + " failed parts";
    }
    gLastUiState = gRunner.state();
  }
  if (!msg.empty()) {
    if (gLog) logMessage(*gLog, ok ? 'I' : 'W', "BE-Matica CmdBuild: {}", msg);
    if (gToast) gToast(msg);
  }
  if (gOnStatus) gOnStatus();
  return ok;
}

void invalidatePending() {
  bool changed = false;
  {
    std::lock_guard lock(gMu);
    if (gRunner.state() == State::Confirming) {
      gRunner.reset();
      changed = true;
    }
  }
  if (changed && gOnStatus) gOnStatus();
}

void tickOnRenderThread(void *level, const std::function<bool(int, int, int)> &isAirAt) {
  if (!gInstalled.load(std::memory_order_acquire) || !level) return;
  if (!gEnabledFlag.load(std::memory_order_relaxed)) {
    // Still drain any pending hologram rechecks if a build just finished/cancelled.
    return;
  }

  const int64_t now = steadyMs();
  drainRecheck(now);

  // Refresh cheats + operator permission every ~500 ms (cheap ECS + LevelData read on render thread).
  bool needPermPoll = false;
  State curState = State::Idle;
  {
    std::lock_guard lock(gMu);
    curState = gRunner.state();
    needPermPoll = !gPerm.known || (now - gLastPermPollMs >= 500);
  }
  if (needPermPoll) {
    const PermissionState fresh = readPermissions(level);
    std::lock_guard lock(gMu);
    const bool changed = fresh.known != gPerm.known || fresh.cheatsEnabled != gPerm.cheatsEnabled ||
                         fresh.permLevel != gPerm.permLevel;
    gPerm = fresh;
    gLastPermPollMs = now;
    if (changed) gStatusDirty = true;
    if (gRunner.state() == State::Running && fresh.known && !fresh.allowed()) {
      gRunner.cancel();
      gExpectingReply.store(false, std::memory_order_release);
      gPendingToast = fresh.missingReason();
      gStatusDirty = true;
    }
    curState = gRunner.state();
  }

  if (curState == State::Running) {
    // Snapshot placedCells outside gMu so we never nest hologram's mutex inside cmdbuild's mutex.
    bool wantSkipCorrect = false;
    {
      std::lock_guard lock(gMu);
      wantSkipCorrect = gRunner.options().skipCorrect && !gRunner.expectsReply();
    }
    const std::unordered_set<uint64_t> placed = wantSkipCorrect ? hologram::placedCells() : std::unordered_set<uint64_t>{};
    auto isAlreadyRight = [&](const CommandOp &op) -> bool {
      if (op.isAir) {
        if (!isAirAt || op.blockCount > 64) return false;
        for (int y = op.minPos[1]; y <= op.maxPos[1]; ++y)
          for (int z = op.minPos[2]; z <= op.maxPos[2]; ++z)
            for (int x = op.minPos[0]; x <= op.maxPos[0]; ++x)
              if (!isAirAt(x, y, z)) return false;
        return true;
      }
      if (!wantSkipCorrect) return false;
      for (int y = op.minPos[1]; y <= op.maxPos[1]; ++y)
        for (int z = op.minPos[2]; z <= op.maxPos[2]; ++z)
          for (int x = op.minPos[0]; x <= op.maxPos[0]; ++x)
            if (placed.count(packWorld(x, y, z)) == 0) return false;
      return true;
    };

    std::optional<SendRequest> req;
    {
      std::lock_guard lock(gMu);
      const State before = gRunner.state();
      req = gRunner.pollSend(now, isAlreadyRight);
      const State after = gRunner.state();
      gExpectingReply.store(gRunner.expectsReply(), std::memory_order_release);
      if (after != before) {
        gPendingToast = gRunner.progress().message;
        gStatusDirty = true;
      }
    }

    if (req.has_value()) {
      const bool sent = sendCommandPacket(level, *req);
      if (!sent) {
        std::lock_guard lock(gMu);
        gRunner.onReply(req->uuidLo, req->uuidHi, {ReplyKind::Failed, "Could not send command packet"});
        gExpectingReply.store(gRunner.expectsReply(), std::memory_order_release);
        gStatusDirty = true;
      }
    }
  }

  flushNotifications(now);
}

}  // namespace bematica::cmdbuild
