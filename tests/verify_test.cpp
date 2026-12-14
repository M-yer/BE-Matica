// Host-side test: cell classification, the incremental scanner and the marker geometry.
#include "verify.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace bematica;
using namespace bematica::verify;

namespace {
int failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                 \
    }                                                             \
  } while (0)

nbt::Tag makeCompound(std::initializer_list<std::pair<const char *, nbt::Tag>> fields) {
  nbt::Tag t;
  t.type = nbt::Type::Compound;
  for (const auto &[k, v] : fields) {
    t.keys.emplace_back(k);
    t.items.push_back(v);
  }
  return t;
}
nbt::Tag makeByte(int v) {
  nbt::Tag t;
  t.type = nbt::Type::Byte;
  t.i = v;
  return t;
}
nbt::Tag makeInt(int v) {
  nbt::Tag t;
  t.type = nbt::Type::Int;
  t.i = v;
  return t;
}
nbt::Tag makeStr(const char *s) {
  nbt::Tag t;
  t.type = nbt::Type::String;
  t.s = s;
  return t;
}
BlockState makeBlock(const char *name, std::initializer_list<std::pair<const char *, nbt::Tag>> fields) {
  BlockState b;
  b.name = name;
  b.states = makeCompound(fields);
  return b;
}

void testStateComparison() {
  const View id{};
  // Door: open_bit is dynamic (opening a door must NOT cause WrongState), facing & hinge ARE checked.
  const BlockState door = makeBlock("minecraft:oak_door", {
      {"minecraft:cardinal_direction", makeStr("north")},
      {"door_hinge_bit", makeByte(0)},
      {"upper_block_bit", makeByte(0)},
      {"open_bit", makeByte(0)},
  });
  CHECK(hasStaticStates(door));
  CHECK(statesMatch(door, id, makeCompound({{"minecraft:cardinal_direction", makeStr("north")},
                                            {"door_hinge_bit", makeByte(0)},
                                            {"upper_block_bit", makeByte(0)},
                                            {"open_bit", makeByte(1)}})));  // open -> still Correct
  CHECK(!statesMatch(door, id, makeCompound({{"minecraft:cardinal_direction", makeStr("south")},
                                             {"door_hinge_bit", makeByte(0)},
                                             {"upper_block_bit", makeByte(0)},
                                             {"open_bit", makeByte(0)}})));  // wrong facing -> WrongState

  // Redstone dust: redstone_signal is dynamic -> hasStaticStates is false, never WrongState.
  const BlockState dust = makeBlock("minecraft:redstone_wire", {{"redstone_signal", makeInt(0)}});
  CHECK(!hasStaticStates(dust));
  CHECK(statesMatch(dust, id, makeCompound({{"redstone_signal", makeInt(15)}})));

  // Lever: open_bit (flipped on/off) ignored, lever_direction checked (including rotated hologram).
  const BlockState lever = makeBlock("minecraft:lever", {{"lever_direction", makeStr("north")}, {"open_bit", makeByte(0)}});
  CHECK(statesMatch(lever, id, makeCompound({{"lever_direction", makeStr("north")}, {"open_bit", makeByte(1)}})));
  CHECK(!statesMatch(lever, id, makeCompound({{"lever_direction", makeStr("west")}, {"open_bit", makeByte(0)}})));
  CHECK(statesMatch(lever, View{.rotation = 1}, makeCompound({{"lever_direction", makeStr("east")}, {"open_bit", makeByte(1)}})));

  // Repeater: facing and repeater_delay checked; extra dynamic states ignored.
  const BlockState rep = makeBlock("minecraft:unpowered_repeater", {
      {"minecraft:cardinal_direction", makeStr("east")},
      {"repeater_delay", makeInt(2)},
  });
  CHECK(statesMatch(rep, id, makeCompound({{"minecraft:cardinal_direction", makeStr("east")}, {"repeater_delay", makeInt(2)}})));
  CHECK(!statesMatch(rep, id, makeCompound({{"minecraft:cardinal_direction", makeStr("east")}, {"repeater_delay", makeInt(0)}})));

  // Comparator: output_lit_bit ignored, output_subtract_bit checked.
  const BlockState cmp = makeBlock("minecraft:unpowered_comparator", {
      {"minecraft:cardinal_direction", makeStr("south")},
      {"output_subtract_bit", makeByte(1)},
      {"output_lit_bit", makeByte(0)},
  });
  CHECK(statesMatch(cmp, id, makeCompound({{"minecraft:cardinal_direction", makeStr("south")},
                                           {"output_subtract_bit", makeByte(1)},
                                           {"output_lit_bit", makeByte(1)}})));
  CHECK(!statesMatch(cmp, id, makeCompound({{"minecraft:cardinal_direction", makeStr("south")},
                                            {"output_subtract_bit", makeByte(0)},
                                            {"output_lit_bit", makeByte(0)}})));

  // Chest: cardinal_direction matches with or without minecraft: prefix.
  const BlockState chest = makeBlock("minecraft:chest", {{"minecraft:cardinal_direction", makeStr("west")}});
  CHECK(statesMatch(chest, id, makeCompound({{"cardinal_direction", makeStr("west")}})));
  CHECK(!statesMatch(chest, id, makeCompound({{"cardinal_direction", makeStr("east")}})));

  // Stairs rotated +90 deg clockwise: east (0) -> south (2).
  const BlockState stairs = makeBlock("minecraft:oak_stairs", {{"weirdo_direction", makeInt(0)}, {"upside_down_bit", makeByte(1)}});
  CHECK(statesMatch(stairs, View{.rotation = 1}, makeCompound({{"weirdo_direction", makeInt(2)}, {"upside_down_bit", makeByte(1)}})));
  CHECK(!statesMatch(stairs, View{.rotation = 1}, makeCompound({{"weirdo_direction", makeInt(0)}, {"upside_down_bit", makeByte(1)}})));

  // Fallback safety: when actualStates is empty or omits a state key, never emit a false WrongState.
  CHECK(statesMatch(stairs, id, makeCompound({})));
  CHECK(statesMatch(stairs, id, makeCompound({{"upside_down_bit", makeByte(1)}})));
}
}  // namespace

int main() {
  CHECK(classify(true, true, false, false) == Cell::Missing);
  CHECK(classify(true, false, true, true) == Cell::Correct);
  CHECK(classify(true, false, true, false) == Cell::WrongState);
  CHECK(classify(true, false, false, true) == Cell::WrongType);
  CHECK(classify(false, true, false, false) == Cell::Skip);
  CHECK(classify(false, false, false, false) == Cell::Extra);

  // A world of 10 cells: the scan sees it in bounded batches, wraps, and tracks counts and changes.
  std::vector<Cell> world{Cell::Correct, Cell::Correct, Cell::Missing, Cell::WrongType, Cell::WrongState,
                          Cell::Extra,   Cell::Skip,    Cell::Missing, Cell::Correct,   Cell::Correct};
  Scanner s;
  s.reset(world.size());
  size_t visits = 0, changes = 0;
  auto visit = [&](size_t i) { return ++visits, world[i]; };
  auto change = [&](size_t, Cell, Cell) { ++changes; };
  s.step(4, visit, change);
  CHECK(visits == 4 && changes == 4 && s.sweeps() == 0);  // Skip -> Correct/Missing/WrongType counted as changes
  CHECK(s.counts().correct == 2 && s.counts().missing == 1 && s.counts().wrongType == 1);
  s.step(6, visit, change);
  CHECK(s.sweeps() == 1 && visits == 10);
  const Counts &c = s.counts();
  CHECK(c.correct == 4 && c.missing == 2 && c.wrongType == 1 && c.wrongState == 1 && c.extra == 1 && c.wanted() == 8);
  s.step(10, visit, change);  // nothing moved: no change reports
  CHECK(changes == 9 && s.sweeps() == 2);
  world[2] = Cell::Correct;  // the player builds one
  world[0] = Cell::Missing;  // and breaks another
  s.step(10, visit, change);
  CHECK(changes == 11 && s.counts().correct == 4 && s.counts().missing == 2);
  s.step(1000, visit, change);  // a budget past the size is one pass at most
  CHECK(visits == 40);
  CHECK(s.set(0, Cell::Correct) && !s.set(0, Cell::Correct) && s.counts().correct == 5);

  s.reset(3);
  CHECK(s.size() == 3 && s.counts().wanted() == 0 && s.sweeps() == 0 && s.state(1) == Cell::Skip);
  s.reset(0);
  s.step(5, [&](size_t) { return Cell::Correct; }, change);  // an empty structure never visits anything
  CHECK(s.sweeps() == 0);

  const std::vector<Marked> marked{{1, 2, 3, Cell::WrongType}, {4, 5, 6, Cell::Extra}, {7, 8, 9, Cell::Correct},
                                   {0, 0, 0, Cell::WrongState}};
  const Markers m = buildMarkers(marked, 100);
  CHECK(m.quads.size() == 3 * 12 && m.lines[0].size() == 12 && m.lines[1].size() == 12 && m.lines[2].size() == 12);
  CHECK(m.quads[0].r == 1.0f && m.quads[0].g < 0.5f);  // red first
  CHECK(buildMarkers(marked, 1).quads.size() == 12);
  CHECK(buildMarkers({}, 5).quads.empty());
  testStateComparison();

  if (failures) return 1;
  std::printf("verify_test: ok\n");
  return 0;
}
