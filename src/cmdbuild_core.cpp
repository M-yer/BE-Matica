#include "cmdbuild_core.hpp"

#include "orient.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <unordered_map>

namespace bematica::cmdbuild {
namespace {

std::string toLower(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
  return out;
}

std::string quoteStr(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 2);
  out.push_back('"');
  for (char c : s) {
    if (c == '"' || c == '\\') out.push_back('\\');
    out.push_back(c);
  }
  out.push_back('"');
  return out;
}

std::string fullBlockName(const std::string &name) {
  if (name.find(':') != std::string::npos) return name;
  return "minecraft:" + name;
}

bool isIntTag(nbt::Type t) {
  return t == nbt::Type::Byte || t == nbt::Type::Short || t == nbt::Type::Int || t == nbt::Type::Long;
}

bool startsWith(std::string_view s, std::string_view prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

}  // namespace

std::string formatBlockSpec(const BlockState &bs, const View &view) {
  const std::string block = fullBlockName(bs.name);
  const size_t n = std::min(bs.states.keys.size(), bs.states.items.size());
  if (n == 0) return block;

  std::map<std::string, std::string> formatted;
  for (size_t i = 0; i < n; ++i) {
    std::string key = bs.states.keys[i];
    const nbt::Tag &tag = bs.states.items[i];
    orient::StateValue sv;
    bool isBool = false;
    if (tag.type == nbt::Type::String) {
      sv.isText = true;
      sv.s = tag.s;
    } else if (isIntTag(tag.type)) {
      sv.isText = false;
      sv.i = static_cast<int>(tag.i);
      isBool = tag.type == nbt::Type::Byte;
    } else {
      continue;
    }

    orient::transformState(block, key, sv, view.rotation, view.mirror);

    // Normalize legacy state keys that Bedrock 1.26 commands reject under their old names.
    if (key == "top_slot_bit" && !sv.isText) {
      std::string newKey;
      orient::StateValue newVal;
      if (orient::legacyFallback(block, key, sv, newKey, newVal)) {
        key = std::move(newKey);
        sv = std::move(newVal);
        isBool = false;
      }
    } else if ((key == "cardinal_direction" || key == "vertical_half") && sv.isText) {
      key = "minecraft:" + key;
    }

    std::string valStr;
    if (sv.isText) valStr = quoteStr(sv.s);
    else if (isBool) valStr = sv.i != 0 ? "true" : "false";
    else valStr = std::to_string(sv.i);
    formatted[key] = std::move(valStr);
  }

  if (formatted.empty()) return block;
  std::string out = block + " [";
  bool first = true;
  for (const auto &[k, v] : formatted) {
    if (!first) out.push_back(',');
    first = false;
    out += quoteStr(k);
    out.push_back('=');
    out += v;
  }
  out.push_back(']');
  return out;
}

Plan buildPlan(const Structure &s, std::array<int, 3> origin, const View &view, const Options &opt,
               const std::unordered_set<uint64_t> *placed) {
  Plan plan;
  plan.origin = origin;
  plan.size = viewSize(s, view);
  const int sx = plan.size[0], sy = plan.size[1], sz = plan.size[2];
  if (sx <= 0 || sy <= 0 || sz <= 0 || s.layers[0].size() < s.volume()) return plan;

  // Deduplicate formatted block specs across palette indices so equivalent blocks merge.
  std::unordered_map<std::string, uint32_t> specIds;
  auto internSpec = [&](std::string spec) -> uint32_t {
    auto [it, added] = specIds.emplace(spec, static_cast<uint32_t>(plan.specs.size()));
    if (added) plan.specs.push_back(std::move(spec));
    return it->second;
  };

  std::vector<int32_t> paletteSpec(s.palette.size(), -1);
  for (size_t k = 0; k < s.palette.size(); ++k) {
    const std::string &name = s.palette[k].name;
    if (name == "minecraft:air" || name == "air" || name == "minecraft:structure_void" ||
        name == "structure_void" || isPistonArm(name))
      continue;
    paletteSpec[k] = static_cast<int32_t>(internSpec(formatBlockSpec(s.palette[k], view)));
  }
  uint32_t airSpecId = UINT32_MAX;
  auto getAirSpec = [&]() -> uint32_t {
    if (airSpecId == UINT32_MAX) airSpecId = internSpec("minecraft:air");
    return airSpecId;
  };

  // Process bottom-up in Y slabs bounded in memory, so even huge structures merge smoothly.
  const size_t layerArea = static_cast<size_t>(sx) * static_cast<size_t>(sz);
  constexpr size_t kMaxSlabCells = 2'000'000;
  const int slabMaxH = std::clamp(static_cast<int>(kMaxSlabCells / std::max<size_t>(1, layerArea)), 1, kMaxFillSpan);

  constexpr int32_t kEmpty = -1;
  std::vector<int32_t> slab;

  for (int yBase = 0; yBase < sy; yBase += slabMaxH) {
    const int slabH = std::min(slabMaxH, sy - yBase);
    slab.assign(static_cast<size_t>(slabH) * layerArea, kEmpty);
    auto cellAt = [&](int x, int ly, int z) -> int32_t & {
      return slab[(static_cast<size_t>(ly) * static_cast<size_t>(sz) + static_cast<size_t>(z)) * static_cast<size_t>(sx) +
                  static_cast<size_t>(x)];
    };

    bool anyInSlab = false;
    for (int ly = 0; ly < slabH; ++ly) {
      const int y = yBase + ly;
      if ((view.layers == View::Layers::Single && y != view.layer) ||
          (view.layers == View::Layers::UpTo && y > view.layer))
        continue;
      const int wy = origin[1] + y;
      for (int z = 0; z < sz; ++z) {
        const int wz = origin[2] + z;
        for (int x = 0; x < sx; ++x) {
          const int wx = origin[0] + x;
          bool wantsAir = false;
          const int32_t pIdx = expectedAt(s, origin, view, {wx, wy, wz}, &wantsAir);
          if (pIdx >= 0) {
            if (opt.skipCorrect && placed && placed->count(packWorld(wx, wy, wz)) > 0) {
              ++plan.skippedAlreadyRight;
              continue;
            }
            const int32_t sid = paletteSpec[pIdx];
            if (sid >= 0) {
              cellAt(x, ly, z) = sid;
              anyInSlab = true;
            }
          } else if (wantsAir) {
            if (opt.skipAir) {
              ++plan.skippedAir;
            } else {
              cellAt(x, ly, z) = static_cast<int32_t>(getAirSpec());
              anyInSlab = true;
            }
          }
        }
      }
    }
    if (!anyInSlab) continue;

    // Greedy 3D rectangular merging within this slab (bottom-up Y, then Z, then X).
    for (int ly = 0; ly < slabH; ++ly) {
      for (int z = 0; z < sz; ++z) {
        for (int x = 0; x < sx; ++x) {
          const int32_t sid = cellAt(x, ly, z);
          if (sid == kEmpty) continue;

          // 1) Extend along +X
          int x2 = x;
          while (x2 + 1 < sx && (x2 + 1 - x + 1) <= kMaxFillSpan && cellAt(x2 + 1, ly, z) == sid) ++x2;
          const size_t dx = static_cast<size_t>(x2 - x + 1);

          // 2) Extend along +Z
          int z2 = z;
          while (z2 + 1 < sz && (z2 + 1 - z + 1) <= kMaxFillSpan &&
                 dx * static_cast<size_t>(z2 + 1 - z + 1) <= kMaxFillVolume) {
            bool rowOk = true;
            for (int ix = x; ix <= x2; ++ix) {
              if (cellAt(ix, ly, z2 + 1) != sid) {
                rowOk = false;
                break;
              }
            }
            if (!rowOk) break;
            ++z2;
          }
          const size_t dz = static_cast<size_t>(z2 - z + 1);

          // 3) Extend along +Y
          int ly2 = ly;
          while (ly2 + 1 < slabH && (ly2 + 1 - ly + 1) <= kMaxFillSpan &&
                 dx * dz * static_cast<size_t>(ly2 + 1 - ly + 1) <= kMaxFillVolume) {
            bool planeOk = true;
            for (int iz = z; iz <= z2 && planeOk; ++iz)
              for (int ix = x; ix <= x2; ++ix)
                if (cellAt(ix, ly2 + 1, iz) != sid) {
                  planeOk = false;
                  break;
                }
            if (!planeOk) break;
            ++ly2;
          }

          // Mark merged region consumed
          for (int iy = ly; iy <= ly2; ++iy)
            for (int iz = z; iz <= z2; ++iz)
              for (int ix = x; ix <= x2; ++ix) cellAt(ix, iy, iz) = kEmpty;

          const uint32_t count = static_cast<uint32_t>(dx * dz * static_cast<size_t>(ly2 - ly + 1));
          CommandOp op;
          op.minPos = {origin[0] + x, origin[1] + yBase + ly, origin[2] + z};
          op.maxPos = {origin[0] + x2, origin[1] + yBase + ly2, origin[2] + z2};
          op.specIndex = static_cast<uint32_t>(sid);
          op.blockCount = count;
          op.isAir = static_cast<uint32_t>(sid) == airSpecId;
          plan.totalBlocks += count;
          plan.ops.push_back(op);
        }
      }
    }
  }
  return plan;
}

std::string formatCommand(const Plan &plan, const CommandOp &op) {
  const std::string &spec = op.specIndex < plan.specs.size() ? plan.specs[op.specIndex] : std::string("minecraft:air");
  if (op.minPos == op.maxPos) {
    return "/setblock " + std::to_string(op.minPos[0]) + " " + std::to_string(op.minPos[1]) + " " +
           std::to_string(op.minPos[2]) + " " + spec;
  }
  return "/fill " + std::to_string(op.minPos[0]) + " " + std::to_string(op.minPos[1]) + " " +
         std::to_string(op.minPos[2]) + " " + std::to_string(op.maxPos[0]) + " " + std::to_string(op.maxPos[1]) +
         " " + std::to_string(op.maxPos[2]) + " " + spec;
}

std::string formatConfirmSummary(const Plan &plan) {
  std::string out = "Confirm command build: " + std::to_string(plan.totalBlocks) +
                    (plan.totalBlocks == 1 ? " block" : " blocks") + " (" + std::to_string(plan.ops.size()) +
                    (plan.ops.size() == 1 ? " command" : " commands") + ") at (" + std::to_string(plan.origin[0]) +
                    ", " + std::to_string(plan.origin[1]) + ", " + std::to_string(plan.origin[2]) + ")";
  if (plan.skippedAlreadyRight > 0)
    out += "; " + std::to_string(plan.skippedAlreadyRight) + " already right skipped";
  return out;
}

Reply classifyOutput(int32_t successCount, const std::vector<OutputMsg> &messages) {
  auto isRefusalId = [](const std::string &low, bool isError) {
    if (low == "commands.generic.disabled" || startsWith(low, "commands.generic.disabled.") ||
        low == "commands.generic.error.permissions" || low == "commands.generic.permission" ||
        startsWith(low, "commands.generic.permission.") || low == "commands.generic.unknown" ||
        low == "commands.generic.notfound" || low == "commands.generic.invalidcontext")
      return true;
    if (!isError) return false;
    for (std::string_view kw : {"permission", "denied", "disabled", "unauthorized", "notallowed", "not_allowed",
                                "operator", "cheats"})
      if (low.find(kw) != std::string_view::npos) return true;
    return false;
  };

  for (const auto &m : messages) {
    const std::string low = toLower(m.messageId);
    if (isRefusalId(low, m.isError)) return {ReplyKind::Refused, m.messageId.empty() ? "Command refused" : m.messageId};
  }
  for (const auto &m : messages) {
    const std::string low = toLower(m.messageId);
    if (low == "commands.setblock.nochange" || low == "commands.fill.nochange" || low == "commands.fill.zero")
      return {ReplyKind::Succeeded, m.messageId};
  }
  if (successCount > 0) return {ReplyKind::Succeeded, messages.empty() ? "" : messages.front().messageId};
  for (const auto &m : messages)
    if (m.isError) return {ReplyKind::Failed, m.messageId.empty() ? "Command failed" : m.messageId};
  if (messages.empty()) return {ReplyKind::Failed, "Command reported 0 changes"};
  return {ReplyKind::Succeeded, messages.front().messageId};
}

// ---- Runner --------------------------------------------------------------------------------------------------------

void Runner::setOptions(const Options &opt) {
  opt_ = opt;
  opt_.commandsPerSec = std::clamp(opt_.commandsPerSec, kMinRate, kMaxRate);
}

void Runner::prepare(Plan &&plan) {
  inFlight_.reset();
  consecutiveTimeouts_ = 0;
  lastError_.clear();
  failedOps_.clear();
  doneBlocks_ = 0;
  doneCmds_ = 0;
  failedBlocks_ = 0;
  failedCmds_ = 0;
  cursor_ = 0;
  plan_ = std::move(plan);
  queue_ = plan_.ops;
  passTotalBlocks_ = plan_.totalBlocks;
  passTotalCmds_ = queue_.size();
  if (queue_.empty()) {
    state_ = State::Done;
  } else {
    state_ = State::Confirming;
  }
}

bool Runner::confirm() {
  if (state_ != State::Confirming || queue_.empty()) return false;
  ++sessionId_;
  seq_ = 0;
  lastSendMs_ = 0;
  consecutiveTimeouts_ = 0;
  lastError_.clear();
  state_ = State::Running;
  return true;
}

bool Runner::pause() {
  if (state_ != State::Running) return false;
  state_ = State::Paused;
  return true;
}

bool Runner::resume() {
  if (state_ != State::Paused) return false;
  consecutiveTimeouts_ = 0;
  lastError_.clear();
  state_ = State::Running;
  finishPassIfDone();
  return true;
}

void Runner::cancel() {
  inFlight_.reset();
  consecutiveTimeouts_ = 0;
  if (state_ != State::Idle) state_ = State::Cancelled;
}

bool Runner::retryFailed() {
  if (failedOps_.empty()) return false;
  if (state_ == State::Running || state_ == State::Confirming) return false;
  inFlight_.reset();
  queue_.swap(failedOps_);
  failedOps_.clear();
  cursor_ = 0;
  passTotalCmds_ = queue_.size();
  passTotalBlocks_ = 0;
  for (const auto &op : queue_) passTotalBlocks_ += op.blockCount;
  doneBlocks_ = 0;
  doneCmds_ = 0;
  failedBlocks_ = 0;
  failedCmds_ = 0;
  ++sessionId_;
  seq_ = 0;
  lastSendMs_ = 0;
  consecutiveTimeouts_ = 0;
  lastError_.clear();
  state_ = State::Running;
  return true;
}

void Runner::reset() {
  inFlight_.reset();
  plan_ = {};
  queue_.clear();
  failedOps_.clear();
  cursor_ = 0;
  passTotalBlocks_ = 0;
  passTotalCmds_ = 0;
  doneBlocks_ = 0;
  doneCmds_ = 0;
  failedBlocks_ = 0;
  failedCmds_ = 0;
  lastSendMs_ = 0;
  consecutiveTimeouts_ = 0;
  lastError_.clear();
  state_ = State::Idle;
}

void Runner::finishPassIfDone() {
  if (state_ == State::Running && !inFlight_.has_value() && cursor_ >= queue_.size()) state_ = State::Done;
}

std::optional<SendRequest> Runner::pollSend(int64_t nowMs, const std::function<bool(const CommandOp &)> &alreadyRight) {
  if (state_ != State::Running) return std::nullopt;

  if (inFlight_.has_value()) {
    if (nowMs - inFlight_->sentAtMs < kReplyTimeoutMs) return std::nullopt;
    const CommandOp timedOut = inFlight_->op;
    inFlight_.reset();
    failedOps_.push_back(timedOut);
    ++failedCmds_;
    failedBlocks_ += timedOut.blockCount;
    lastError_ = "Timed out waiting for server reply";
    if (++consecutiveTimeouts_ >= kMaxConsecutiveTimeouts) {
      state_ = State::Paused;
      lastError_ = "Paused: server did not reply to " + std::to_string(kMaxConsecutiveTimeouts) + " commands";
      return std::nullopt;
    }
    finishPassIfDone();
    if (state_ != State::Running) return std::nullopt;
  }

  const int rate = std::clamp(opt_.commandsPerSec, kMinRate, kMaxRate);
  const int64_t intervalMs = 1000 / rate;
  if (lastSendMs_ > 0 && nowMs - lastSendMs_ < intervalMs) return std::nullopt;

  while (cursor_ < queue_.size()) {
    const CommandOp op = queue_[cursor_++];
    if (opt_.skipCorrect && alreadyRight && alreadyRight(op)) {
      ++doneCmds_;
      doneBlocks_ += op.blockCount;
      continue;
    }
    const uint64_t uuidHi = (static_cast<uint64_t>(sessionId_) << 32) | static_cast<uint64_t>(++seq_);
    inFlight_ = InFlight{uuidHi, nowMs, op};
    lastSendMs_ = nowMs;
    return SendRequest{kMagicUuidLo, uuidHi, formatCommand(plan_, op), op};
  }

  finishPassIfDone();
  return std::nullopt;
}

bool Runner::onReply(uint64_t uuidLo, uint64_t uuidHi, const Reply &reply, CommandOp *completedOpOut) {
  if (uuidLo != kMagicUuidLo || !inFlight_.has_value() || inFlight_->uuidHi != uuidHi) return false;
  const CommandOp op = inFlight_->op;
  inFlight_.reset();
  consecutiveTimeouts_ = 0;

  if (reply.kind == ReplyKind::Refused) {
    lastError_ = reply.detail.empty() ? "Command refused by server" : reply.detail;
    state_ = State::Refused;
    return true;
  }
  if (reply.kind == ReplyKind::Succeeded) {
    ++doneCmds_;
    doneBlocks_ += op.blockCount;
    if (completedOpOut) *completedOpOut = op;
  } else {
    failedOps_.push_back(op);
    ++failedCmds_;
    failedBlocks_ += op.blockCount;
    lastError_ = reply.detail.empty() ? "Command failed" : reply.detail;
  }
  finishPassIfDone();
  return true;
}

std::string Runner::statusMessage() const {
  const auto pct = [&]() -> int {
    return passTotalBlocks_ == 0 ? 100 : static_cast<int>((doneBlocks_ * 100) / passTotalBlocks_);
  };
  switch (state_) {
  case State::Idle:
    return "Ready. Load a structure and tap Build with commands.";
  case State::Confirming:
    return formatConfirmSummary(plan_);
  case State::Running:
    return "Building: " + std::to_string(doneBlocks_) + " / " + std::to_string(passTotalBlocks_) + " blocks (" +
           std::to_string(pct()) + "%), " + std::to_string(doneCmds_) + " / " + std::to_string(passTotalCmds_) +
           " cmds" + (failedCmds_ ? (", " + std::to_string(failedCmds_) + " failed") : "");
  case State::Paused:
    return "Paused at " + std::to_string(doneBlocks_) + " / " + std::to_string(passTotalBlocks_) + " blocks (" +
           std::to_string(pct()) + "%)" + (lastError_.empty() ? "" : " — " + lastError_);
  case State::Refused:
    return "Stopped: command refused (" + (lastError_.empty() ? "permission denied" : lastError_) + ")";
  case State::Done:
    if (passTotalCmds_ == 0) {
      return plan_.skippedAlreadyRight > 0
                 ? "Nothing to place: all " + std::to_string(plan_.skippedAlreadyRight) + " blocks are already right."
                 : "Nothing to place in the current layer view.";
    }
    if (failedCmds_ > 0) {
      return "Finished with " + std::to_string(failedCmds_) + " failed " +
             (failedCmds_ == 1 ? "part" : "parts") + " (" + std::to_string(doneBlocks_) + " / " +
             std::to_string(passTotalBlocks_) + " blocks placed). Tap Retry failed parts.";
    }
    return "Done: placed " + std::to_string(doneBlocks_) + " blocks in " + std::to_string(doneCmds_) +
           (doneCmds_ == 1 ? " command." : " commands.");
  case State::Cancelled:
    return "Cancelled (" + std::to_string(doneBlocks_) + " / " + std::to_string(passTotalBlocks_) + " blocks placed).";
  }
  return {};
}

Progress Runner::progress() const {
  return {
      .state = state_,
      .origin = plan_.origin,
      .totalBlocks = passTotalBlocks_,
      .doneBlocks = doneBlocks_,
      .failedBlocks = failedBlocks_,
      .totalCmds = passTotalCmds_,
      .doneCmds = doneCmds_,
      .failedCmds = failedCmds_,
      .skippedAlreadyRight = plan_.skippedAlreadyRight,
      .message = statusMessage(),
  };
}

}  // namespace bematica::cmdbuild
