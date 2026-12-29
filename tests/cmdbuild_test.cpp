#include "cmdbuild_core.hpp"

#include <cassert>
#include <cstdio>
#include <set>
#include <string>
#include <unordered_set>

using namespace bematica;
using namespace bematica::cmdbuild;

namespace {

Structure makeBox(int sx, int sy, int sz, std::vector<BlockState> palette, int32_t fillIdx = 0) {
  Structure s;
  s.size = {sx, sy, sz};
  s.palette = std::move(palette);
  s.layers[0].assign(s.volume(), fillIdx);
  s.layers[1].assign(s.volume(), -1);
  return s;
}

BlockState block(std::string name) {
  BlockState bs;
  bs.name = std::move(name);
  bs.states = nbt::makeCompound();
  return bs;
}

void testFormatting() {
  View id{};
  assert(formatBlockSpec(block("minecraft:stone"), id) == "minecraft:stone");
  assert(formatBlockSpec(block("stone"), id) == "minecraft:stone");
  assert(formatBlockSpec(block("custom:lamp"), id) == "custom:lamp");

  BlockState stairs = block("minecraft:oak_stairs");
  nbt::put(stairs.states, "weirdo_direction", nbt::makeInt(nbt::Type::Int, 0));  // east
  nbt::put(stairs.states, "upside_down_bit", nbt::makeInt(nbt::Type::Byte, 1));
  assert(formatBlockSpec(stairs, id) == "minecraft:oak_stairs [\"upside_down_bit\"=true,\"weirdo_direction\"=0]");

  // Rotate +90 clockwise: east (0) -> south (2).
  View rot90{.rotation = 1, .mirror = false};
  assert(formatBlockSpec(stairs, rot90) == "minecraft:oak_stairs [\"upside_down_bit\"=true,\"weirdo_direction\"=2]");

  // Legacy top_slot_bit -> minecraft:vertical_half, unprefixed cardinal_direction -> minecraft:cardinal_direction.
  BlockState slab = block("minecraft:stone_slab");
  nbt::put(slab.states, "top_slot_bit", nbt::makeInt(nbt::Type::Byte, 1));
  assert(formatBlockSpec(slab, id) == "minecraft:stone_slab [\"minecraft:vertical_half\"=\"top\"]");

  BlockState chest = block("minecraft:chest");
  nbt::put(chest.states, "cardinal_direction", nbt::makeString("north"));
  assert(formatBlockSpec(chest, rot90) == "minecraft:chest [\"minecraft:cardinal_direction\"=\"east\"]");
}

void testMergeAndLimits() {
  // 1x1 -> /setblock
  {
    Structure s = makeBox(1, 1, 1, {block("minecraft:stone")}, 0);
    Options opt{};
    Plan p = buildPlan(s, {10, 64, -5}, View{}, opt);
    assert(p.totalBlocks == 1);
    assert(p.ops.size() == 1);
    assert(formatCommand(p, p.ops[0]) == "/setblock 10 64 -5 minecraft:stone");
    const std::string confirm = formatConfirmSummary(p);
    assert(confirm.find("1 block") != std::string::npos);
    assert(confirm.find("(10, 64, -5)") != std::string::npos);
  }

  // 4x3x2 uniform cube -> single /fill
  {
    Structure s = makeBox(4, 3, 2, {block("minecraft:oak_planks")}, 0);
    Options opt{};
    Plan p = buildPlan(s, {100, 70, 200}, View{}, opt);
    assert(p.totalBlocks == 24);
    assert(p.ops.size() == 1);
    assert(formatCommand(p, p.ops[0]) == "/fill 100 70 200 103 72 201 minecraft:oak_planks");
  }

  // Equivalent palette entries with same effective spec merge into one fill.
  {
    Structure s = makeBox(3, 1, 1, {block("minecraft:stone"), block("stone")}, 0);
    s.layers[0][s.index(1, 0, 0)] = 1;
    Plan p = buildPlan(s, {0, 0, 0}, View{}, Options{});
    assert(p.ops.size() == 1);
    assert(p.totalBlocks == 3);
    assert(formatCommand(p, p.ops[0]) == "/fill 0 0 0 2 0 0 minecraft:stone");
  }

  // Large 40x16x16 cube (10240 blocks) splits cleanly respecting kMaxFillSpan (32) and kMaxFillVolume (4096)
  // and covers every cell exactly once in bottom-up order.
  {
    Structure s = makeBox(40, 16, 16, {block("minecraft:glass")}, 0);
    Plan p = buildPlan(s, {5, 10, -20}, View{}, Options{});
    assert(p.totalBlocks == 40u * 16u * 16u);
    assert(p.ops.size() >= 3);
    assert(p.ops.size() <= 16);
    std::set<std::array<int, 3>> covered;
    int prevMinY = -1000000;
    for (const auto &op : p.ops) {
      const int dx = op.maxPos[0] - op.minPos[0] + 1;
      const int dy = op.maxPos[1] - op.minPos[1] + 1;
      const int dz = op.maxPos[2] - op.minPos[2] + 1;
      assert(dx >= 1 && dx <= kMaxFillSpan);
      assert(dy >= 1 && dy <= kMaxFillSpan);
      assert(dz >= 1 && dz <= kMaxFillSpan);
      assert(static_cast<size_t>(dx) * dy * dz <= kMaxFillVolume);
      assert(static_cast<uint32_t>(dx * dy * dz) == op.blockCount);
      assert(op.minPos[1] >= prevMinY);
      prevMinY = op.minPos[1];
      for (int y = op.minPos[1]; y <= op.maxPos[1]; ++y)
        for (int z = op.minPos[2]; z <= op.maxPos[2]; ++z)
          for (int x = op.minPos[0]; x <= op.maxPos[0]; ++x) {
            auto [it, inserted] = covered.insert({x, y, z});
            assert(inserted);
          }
    }
    assert(covered.size() == 40u * 16u * 16u);
  }
}

void testSkipAirSkipCorrectAndLayers() {
  // Palette: 0 = stone, 1 = air, 2 = structure_void, 3 = piston_arm_collision
  Structure s = makeBox(4, 2, 1,
                        {block("minecraft:stone"), block("minecraft:air"), block("minecraft:structure_void"),
                         block("minecraft:piston_arm_collision")},
                        0);
  s.layers[0][s.index(1, 0, 0)] = 1;  // air
  s.layers[0][s.index(2, 0, 0)] = 2;  // structure_void (always skipped)
  s.layers[0][s.index(3, 0, 0)] = 3;  // piston arm (always skipped)

  // skipAir = true: only 1 stone on y=0 + 4 stone on y=1 = 5 blocks.
  {
    Options opt{};
    opt.skipAir = true;
    Plan p = buildPlan(s, {0, 10, 0}, View{}, opt);
    assert(p.totalBlocks == 5);
    assert(p.skippedAir == 1);
  }

  // skipAir = false: includes explicit air cell at (1, 10, 0) -> 6 blocks.
  {
    Options opt{};
    opt.skipAir = false;
    Plan p = buildPlan(s, {0, 10, 0}, View{}, opt);
    assert(p.totalBlocks == 6);
    bool foundAir = false;
    for (const auto &op : p.ops)
      if (op.isAir) {
        foundAir = true;
        assert(formatCommand(p, op) == "/setblock 1 10 0 minecraft:air");
      }
    assert(foundAir);
  }

  // skipCorrect = true: already-right stone cells at y=1 (x=1,2) skipped, splitting row into x=0 and x=3.
  {
    std::unordered_set<uint64_t> placed{packWorld(1, 11, 0), packWorld(2, 11, 0)};
    Options opt{};
    opt.skipAir = true;
    opt.skipCorrect = true;
    Plan p = buildPlan(s, {0, 10, 0}, View{}, opt, &placed);
    assert(p.skippedAlreadyRight == 2);
    assert(p.totalBlocks == 3);  // (0,10,0), (0,11,0), (3,11,0)
  }

  // Single layer view: only y=1 (4 stone blocks -> 1 /fill).
  {
    View v{};
    v.layers = View::Layers::Single;
    v.layer = 1;
    Plan p = buildPlan(s, {0, 10, 0}, v, Options{});
    assert(p.totalBlocks == 4);
    assert(p.ops.size() == 1);
    assert(formatCommand(p, p.ops[0]) == "/fill 0 11 0 3 11 0 minecraft:stone");
  }
}

void testClassifyOutput() {
  assert(classifyOutput(0, {{true, "commands.generic.disabled"}}).kind == ReplyKind::Refused);
  assert(classifyOutput(0, {{true, "commands.generic.disabled.editorLocked"}}).kind == ReplyKind::Refused);
  assert(classifyOutput(0, {{true, "commands.generic.error.permissions"}}).kind == ReplyKind::Refused);
  assert(classifyOutput(0, {{true, "commands.generic.permission.selector"}}).kind == ReplyKind::Refused);
  assert(classifyOutput(0, {{true, "commands.generic.unknown"}}).kind == ReplyKind::Refused);
  assert(classifyOutput(0, {{true, "You do not have permission to use /fill"}}).kind == ReplyKind::Refused);

  assert(classifyOutput(0, {{true, "commands.setblock.noChange"}}).kind == ReplyKind::Succeeded);
  assert(classifyOutput(0, {{false, "commands.fill.noChange"}}).kind == ReplyKind::Succeeded);
  assert(classifyOutput(12, {{false, "commands.fill.success"}}).kind == ReplyKind::Succeeded);
  assert(classifyOutput(4, {}).kind == ReplyKind::Succeeded);

  assert(classifyOutput(0, {{true, "commands.fill.outOfWorld"}}).kind == ReplyKind::Failed);
  assert(classifyOutput(0, {{true, "commands.setblock.failed"}}).kind == ReplyKind::Failed);
  assert(classifyOutput(0, {}).kind == ReplyKind::Failed);
}

void testRunnerLifecycleAndSafety() {
  // Default options: off by default!
  Options opt{};
  assert(!opt.enabled);
  assert(opt.skipAir);
  assert(opt.skipCorrect);
  assert(opt.commandsPerSec == kDefaultRate);

  // Build 4 distinct 1-block ops so we can test pacing, pause/resume, failure + retry, refusal, cancel.
  Structure s = makeBox(4, 1, 1,
                        {block("minecraft:stone"), block("minecraft:dirt"), block("minecraft:oak_planks"),
                         block("minecraft:cobblestone")},
                        0);
  s.layers[0][s.index(1, 0, 0)] = 1;
  s.layers[0][s.index(2, 0, 0)] = 2;
  s.layers[0][s.index(3, 0, 0)] = 3;

  // 1) Normal run with pacing, pause/resume, one failed part, then retryFailed().
  {
    Runner r;
    opt.enabled = true;
    opt.commandsPerSec = 5;  // 200 ms interval
    r.setOptions(opt);
    r.prepare(buildPlan(s, {10, 64, 20}, View{}, opt));
    assert(r.state() == State::Confirming);
    assert(r.progress().totalBlocks == 4);
    assert(r.progress().totalCmds == 4);
    assert(!r.pollSend(1000).has_value());  // cannot send before confirmation

    assert(r.confirm());
    assert(r.state() == State::Running);

    // Op 1 sends immediately at t=1000
    auto req1 = r.pollSend(1000);
    assert(req1.has_value());
    assert(req1->command == "/setblock 10 64 20 minecraft:stone");
    // While in-flight, cannot send op 2
    assert(!r.pollSend(1500).has_value());
    // Wrong UUID ignored
    assert(!r.onReply(0x1234, req1->uuidHi, {ReplyKind::Succeeded, ""}));
    // Right UUID succeeds at t=1010
    CommandOp doneOp{};
    assert(r.onReply(req1->uuidLo, req1->uuidHi, {ReplyKind::Succeeded, "commands.setblock.success"}, &doneOp));
    assert(doneOp.minPos == (std::array<int, 3>{10, 64, 20}));
    assert(r.progress().doneBlocks == 1);

    // Pacing blocks op 2 before 1000 + 200 = 1200 ms
    assert(!r.pollSend(1150).has_value());
    auto req2 = r.pollSend(1200);
    assert(req2.has_value());
    assert(req2->command == "/setblock 11 64 20 minecraft:dirt");

    // Pause while op 2 is in flight; reply still accepted, op 3 does NOT send while paused
    assert(r.pause());
    assert(r.state() == State::Paused);
    assert(r.onReply(req2->uuidLo, req2->uuidHi, {ReplyKind::Failed, "commands.setblock.outOfWorld"}));
    assert(r.progress().failedCmds == 1);
    assert(!r.pollSend(2000).has_value());

    // Resume: op 3 sends, op 4 skipped dynamically by alreadyRight callback -> Done!
    assert(r.resume());
    auto req3 = r.pollSend(2000, [](const CommandOp &op) { return op.minPos[0] == 13; });
    assert(req3.has_value());
    assert(req3->command == "/setblock 12 64 20 minecraft:oak_planks");
    assert(r.onReply(req3->uuidLo, req3->uuidHi, {ReplyKind::Succeeded, ""}));
    // Poll again after pacing: op 4 is skipped by alreadyRight -> Done with 1 failed op!
    auto req4 = r.pollSend(2200, [](const CommandOp &op) { return op.minPos[0] == 13; });
    assert(!req4.has_value());
    assert(r.state() == State::Done);
    assert(r.progress().doneBlocks == 3);
    assert(r.progress().failedCmds == 1);

    // Retry failed parts: ONLY op 2 (dirt at 11,64,20) runs!
    assert(r.retryFailed());
    assert(r.state() == State::Running);
    assert(r.progress().totalCmds == 1);
    auto retryReq = r.pollSend(3000);
    assert(retryReq.has_value());
    assert(retryReq->command == "/setblock 11 64 20 minecraft:dirt");
    assert(r.onReply(retryReq->uuidLo, retryReq->uuidHi, {ReplyKind::Succeeded, ""}));
    assert(r.state() == State::Done);
    assert(r.progress().failedCmds == 0);
    assert(r.progress().doneBlocks == 1);
    assert(!r.retryFailed());
  }

  // 2) Refusal stops at once: op 1 refused -> no op 2 ever sent!
  {
    Runner r;
    r.setOptions(opt);
    r.prepare(buildPlan(s, {0, 64, 0}, View{}, opt));
    assert(r.confirm());
    auto req1 = r.pollSend(1000);
    assert(req1.has_value());
    assert(r.onReply(req1->uuidLo, req1->uuidHi, {ReplyKind::Refused, "commands.generic.disabled"}));
    assert(r.state() == State::Refused);
    assert(r.progress().message.find("commands.generic.disabled") != std::string::npos);
    assert(!r.pollSend(5000).has_value());
  }

  // 3) 3 consecutive timeouts auto-pause instead of flooding a dead connection.
  {
    Runner r;
    r.setOptions(opt);
    r.prepare(buildPlan(s, {0, 64, 0}, View{}, opt));
    assert(r.confirm());
    int64_t t = 1000;
    for (int i = 0; i < kMaxConsecutiveTimeouts; ++i) {
      auto req = r.pollSend(t);
      assert(req.has_value());
      t += kReplyTimeoutMs;
    }
    assert(!r.pollSend(t).has_value());
    assert(r.state() == State::Paused);
    assert(r.progress().failedCmds == kMaxConsecutiveTimeouts);
  }

  // 4) Cancel stops immediately.
  {
    Runner r;
    r.setOptions(opt);
    r.prepare(buildPlan(s, {0, 64, 0}, View{}, opt));
    assert(r.confirm());
    assert(r.pollSend(1000).has_value());
    r.cancel();
    assert(r.state() == State::Cancelled);
    assert(!r.expectsReply());
    assert(!r.pollSend(5000).has_value());
  }
}

}  // namespace

int main() {
  testFormatting();
  testMergeAndLimits();
  testSkipAirSkipCorrectAndLayers();
  testClassifyOutput();
  testRunnerLifecycleAndSafety();
  std::puts("cmdbuild_test OK");
  return 0;
}
