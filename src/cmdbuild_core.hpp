#pragma once

#include "mcstructure.hpp"
#include "mesh.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

// Game-free command builder logic: Bedrock /fill and /setblock formatting, rectangular run merging,
// server reply classification, pacing, pause/resume/cancel, and retry of failed parts.
namespace bematica::cmdbuild {

constexpr int kMinRate = 1;
constexpr int kMaxRate = 20;
constexpr int kDefaultRate = 5;           // commands/sec: paced so chat and server are not flooded
constexpr int kMaxFillSpan = 32;          // max blocks along any single axis in one /fill
constexpr size_t kMaxFillVolume = 4096;   // well under Bedrock's 32,768 limit; chunk- and server-friendly
constexpr int64_t kReplyTimeoutMs = 3000;
constexpr int kMaxConsecutiveTimeouts = 3;
// Marks CommandRequestPacket UUIDs sent by BE-Matica ("BEMATICA" in ASCII) so handleOutput matches only our commands.
constexpr uint64_t kMagicUuidLo = 0x42454D4154494341ULL;

struct Options {
  bool enabled = false;           // off by default
  bool skipAir = true;            // leave explicit air out unless turned off
  bool skipCorrect = true;        // skip blocks already right in the world
  int commandsPerSec = kDefaultRate;
};

struct CommandOp {
  std::array<int, 3> minPos{};
  std::array<int, 3> maxPos{};
  uint32_t specIndex = 0;
  uint32_t blockCount = 0;
  bool isAir = false;
};

struct Plan {
  std::array<int, 3> origin{};
  std::array<int, 3> size{};
  std::vector<std::string> specs;
  std::vector<CommandOp> ops;
  size_t totalBlocks = 0;
  size_t skippedAlreadyRight = 0;
  size_t skippedAir = 0;
};

// Formats a Bedrock 1.26 block spec ("minecraft:oak_stairs [\"upside_down_bit\"=true,\"weirdo_direction\"=2]")
// with `view`'s rotation and mirror applied.
std::string formatBlockSpec(const BlockState &bs, const View &view);

// Plans /setblock and merged /fill commands for `s` at `origin` under `view`, bottom-up.
// `placed` (optional) holds packWorld() keys of non-air cells already right in the world.
Plan buildPlan(const Structure &s, std::array<int, 3> origin, const View &view, const Options &opt,
               const std::unordered_set<uint64_t> *placed = nullptr);

// Formats one op as "/setblock x y z <spec>" or "/fill x1 y1 z1 x2 y2 z2 <spec>".
std::string formatCommand(const Plan &plan, const CommandOp &op);

// Plain confirmation message showing block count, command count, and target position.
std::string formatConfirmSummary(const Plan &plan);

struct OutputMsg {
  bool isError = false;
  std::string messageId;
};

enum class ReplyKind : uint8_t {
  Succeeded,  // placed blocks or no-change (already identical)
  Refused,    // missing cheats / operator permission / unknown command -> stop at once
  Failed,     // unloaded chunk / out of world / syntax / timeout -> keep for retry
};

struct Reply {
  ReplyKind kind = ReplyKind::Failed;
  std::string detail;
};

Reply classifyOutput(int32_t successCount, const std::vector<OutputMsg> &messages);

enum class State : uint8_t {
  Idle,
  Confirming,
  Running,
  Paused,
  Refused,
  Done,
  Cancelled,
};

struct Progress {
  State state = State::Idle;
  std::array<int, 3> origin{};
  size_t totalBlocks = 0;
  size_t doneBlocks = 0;
  size_t failedBlocks = 0;
  size_t totalCmds = 0;
  size_t doneCmds = 0;
  size_t failedCmds = 0;
  size_t skippedAlreadyRight = 0;
  std::string message;
};

struct SendRequest {
  uint64_t uuidLo = kMagicUuidLo;
  uint64_t uuidHi = 0;
  std::string command;
  CommandOp op;
};

class Runner {
public:
  void setOptions(const Options &opt);
  const Options &options() const { return opt_; }

  // Enters Confirming (or Done immediately if plan has 0 ops).
  void prepare(Plan &&plan);
  bool confirm();
  bool pause();
  bool resume();
  void cancel();
  bool retryFailed();
  void reset();

  bool expectsReply() const { return inFlight_.has_value(); }
  State state() const { return state_; }
  Progress progress() const;

  // Polls whether the next paced command should be sent at `nowMs`.
  // `alreadyRight` (optional) is called when `opt_.skipCorrect` is true; returning true skips that op.
  std::optional<SendRequest> pollSend(int64_t nowMs, const std::function<bool(const CommandOp &)> &alreadyRight = {});

  // Feeds a server CommandOutput reply. Returns true if the UUID matched the in-flight command.
  // If the command succeeded and `completedOpOut` is non-null, writes the completed op there.
  bool onReply(uint64_t uuidLo, uint64_t uuidHi, const Reply &reply, CommandOp *completedOpOut = nullptr);

private:
  struct InFlight {
    uint64_t uuidHi = 0;
    int64_t sentAtMs = 0;
    CommandOp op;
  };

  void finishPassIfDone();
  std::string statusMessage() const;

  Options opt_;
  State state_ = State::Idle;
  Plan plan_;
  std::vector<CommandOp> queue_;
  std::vector<CommandOp> failedOps_;
  size_t cursor_ = 0;
  size_t passTotalBlocks_ = 0;
  size_t passTotalCmds_ = 0;
  size_t doneBlocks_ = 0;
  size_t doneCmds_ = 0;
  size_t failedBlocks_ = 0;
  size_t failedCmds_ = 0;
  std::optional<InFlight> inFlight_;
  int64_t lastSendMs_ = 0;
  int consecutiveTimeouts_ = 0;
  uint32_t sessionId_ = 0;
  uint32_t seq_ = 0;
  std::string lastError_;
};

}  // namespace bematica::cmdbuild
