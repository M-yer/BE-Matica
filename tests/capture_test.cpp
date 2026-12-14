// Host-side test: capturing a fake world, saving and loading it back, and the material progress table.
#include "capture.hpp"
#include "library.hpp"
#include "mcstructure.hpp"
#include "mesh.hpp"

#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <unordered_set>

using namespace bematica;

namespace {

int failures = 0;

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
      ++failures;                                                      \
    }                                                                  \
  } while (0)

// Block ids are small numbers here: 1 air, 2 stone, 3 oak stairs facing east.
BlockState describe(uintptr_t id) {
  BlockState bs;
  bs.version = 18168865;
  bs.states = nbt::makeCompound();
  if (id == 1) bs.name = "minecraft:air";
  else if (id == 2) bs.name = "minecraft:stone";
  else {
    bs.name = "minecraft:oak_stairs";
    nbt::put(bs.states, "weirdo_direction", nbt::makeInt(nbt::Type::Int, 0));
    nbt::put(bs.states, "upside_down_bit", nbt::makeInt(nbt::Type::Byte, 1));
  }
  return bs;
}

// World cell -> block id: a stone floor at y = 64, stairs on top of x = 10, air elsewhere.
uintptr_t world(int x, int y, int z) { return y == 64 ? 2 : (y == 65 && x == 10 && z == 5) ? 3 : 1; }

void captureRoundTrip() {
  const Box box = boxOf({12, 66, 8}, {9, 64, 5});  // corners given in any order
  CHECK((box.min == std::array<int, 3>{9, 64, 5}) && (box.max == std::array<int, 3>{12, 66, 8}));
  CHECK(box.size()[0] == 4 && box.size()[1] == 3 && box.size()[2] == 4 && box.volume() == 48);
  CHECK(checkBox(box).empty());

  Capture cap(box);
  size_t steps = 0;
  while (!cap.step([](int x, int y, int z) { return Capture::Cell{true, world(x, y, z)}; }, 7)) ++steps;
  CHECK(steps == 6);  // 48 cells in batches of 7: six full batches, the last finishes it
  CHECK(cap.done() == cap.total() && cap.missingChunks().empty());
  Structure s = cap.build(describe);
  CHECK(s.palette.size() == 3);
  CHECK(s.origin == box.min);

  const auto bytes = saveMcstructure(s);
  Structure back;
  std::string error;
  CHECK(loadMcstructure(bytes, back, error));
  CHECK(back.size == s.size && back.origin == s.origin && back.volume() == 48);
  for (int x = 0; x < 4; ++x)
    for (int y = 0; y < 3; ++y)
      for (int z = 0; z < 4; ++z) {
        const int32_t idx = back.layers[0][back.index(x, y, z)];
        CHECK(idx >= 0);
        CHECK(back.palette[idx].name == describe(world(9 + x, 64 + y, 5 + z)).name);
        CHECK(back.layers[1][back.index(x, y, z)] == -1);
      }
  const int32_t stairs = back.layers[0][back.index(1, 1, 0)];  // world 10, 65, 5
  CHECK(back.palette[stairs].name == "minecraft:oak_stairs");
  const nbt::Tag *bit = back.palette[stairs].states.get("upside_down_bit", nbt::Type::Byte);
  CHECK(bit && bit->i == 1);
  const nbt::Tag *dir = back.palette[stairs].states.get("weirdo_direction", nbt::Type::Int);
  CHECK(dir && dir->i == 0);
  CHECK(back.palette[stairs].version == 18168865);
}

void unloadedChunks() {
  // Chunk x = -1 (world x -16..-1) is not loaded: a box over x -2..1 reports exactly that chunk.
  Capture cap(boxOf({-2, 64, 0}, {1, 64, 0}));
  cap.step([](int x, int, int) { return Capture::Cell{x >= 0, 1}; }, 100);
  CHECK(cap.done() == cap.total());
  CHECK(cap.missingChunks().size() == 1 && cap.missingChunks().begin()->first == -1 &&
        cap.missingChunks().begin()->second == 0);
}

void limits() {
  CHECK(checkBox(boxOf({0, 0, 0}, {63, 383, 63})).empty());  // a full structure block
  CHECK(!checkBox(boxOf({0, 0, 0}, {512, 0, 0})).empty());   // 513 wide
  CHECK(!checkBox(boxOf({0, 0, 0}, {299, 299, 299})).empty());  // 27 M blocks
}

void materials() {
  // 2 x 2 x 1 (x, y, z): the bottom row is stone, stone; the top row is dirt, air.
  Structure s;
  s.size = {2, 2, 1};
  s.palette = {describe(2), {"minecraft:dirt", nbt::makeCompound(), 0}, describe(1)};
  s.layers[0] = {0, 1, 0, 2};  // index (x * 2 + y)
  s.layers[1].assign(4, -1);
  const std::array<int, 3> origin{100, 64, 200};
  View view;
  // Stone at x = 100 and 101 (y 64) and dirt at x = 100, y 65. Built: the stone at x = 100 only.
  std::unordered_set<uint64_t> placed{packWorld(100, 64, 200)};
  const std::map<std::string, size_t> inventory{{"minecraft:stone", 5}};

  auto mats = materialProgress(s, origin, view, false, placed, &inventory);
  CHECK(mats.size() == 2);
  CHECK(mats[0].name == "stone" && mats[0].count == 2 && mats[0].missing == 1 && mats[0].have == 5 && mats[0].haveKnown);
  CHECK(mats[1].name == "dirt" && mats[1].count == 1 && mats[1].missing == 1 && mats[1].have == 0);

  placed.insert(packWorld(100, 65, 200));
  placed.insert(packWorld(101, 64, 200));
  mats = materialProgress(s, origin, view, false, placed, nullptr);
  CHECK(mats[0].missing == 0 && mats[1].missing == 0 && !mats[0].haveKnown);

  // Visible layers: only layer 1 (y = 65) shown, so stone is not needed at all and dirt is built.
  view.layers = View::Layers::Single;
  view.layer = 1;
  mats = materialProgress(s, origin, view, true, placed, nullptr);
  CHECK(mats.size() == 1 && mats[0].name == "dirt" && mats[0].count == 1 && mats[0].missing == 0);
  // ... while the whole-structure scope still sees both, with hidden layers' built blocks counted.
  mats = materialProgress(s, origin, view, false, placed, nullptr);
  CHECK(mats.size() == 2 && mats[0].count == 2 && mats[0].missing == 0);

  // Packing is reversible, negative coordinates included.
  CHECK((unpackWorld(packWorld(-3, 70, -1000)) == std::array<int, 3>{-3, 70, -1000}));
}

void meshSectionsAndBudget() {
  // Large 64x32x64 (131k cells) hollow/ribbed structure to exercise section partitioning, culling, and build speed.
  Structure s;
  s.size = {64, 32, 64};
  s.palette = {describe(1), describe(2)};
  s.layers[0].assign(s.volume(), 0);
  s.layers[1].assign(s.volume(), -1);
  for (int x = 0; x < 64; ++x)
    for (int y = 0; y < 32; ++y)
      for (int z = 0; z < 64; ++z)
        if ((x & 1) == 0 && (y & 1) == 0 && (z & 1) == 0) s.layers[0][s.index(x, y, z)] = 1;  // 16384 isolated blocks -> 98304 quads

  const auto t0 = std::chrono::steady_clock::now();
  const HologramMesh mesh = buildMesh(s, {0, 64, 0}, {}, 200000);
  const auto buildMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  CHECK(mesh.quads.size() == 16384 * 6);
  CHECK(mesh.blockLines.size() == 16384 * 12);
  CHECK(mesh.hasOutlines && mesh.sections.size() == 4 * 2 * 4);  // 32 sections of 16^3

  size_t secQuads = 0, secLines = 0;
  for (const auto &sec : mesh.sections) secQuads += sec.quadCount, secLines += sec.lineCount;
  CHECK(secQuads == mesh.quads.size() && secLines == mesh.blockLines.size());

  // Outlines disabled skips all blockLines work.
  const HologramMesh noOut = buildMesh(s, {0, 64, 0}, {}, 200000, nullptr, nullptr, false);
  CHECK(!noOut.hasOutlines && noOut.blockLines.empty() && noOut.quads.size() == mesh.quads.size());

  // Section culling: standing at (0, 64, 0), per-frame budgets cap work and sort nearest-first.
  std::vector<uint32_t> qSecs, lSecs;
  selectVisibleSections(mesh.sections, {0.0f, 64.0f, 0.0f}, 96.0f, 48.0f, 32768, 24576, qSecs, lSecs);
  CHECK(!qSecs.empty() && qSecs.size() < mesh.sections.size());
  CHECK(!lSecs.empty() && lSecs.size() < mesh.sections.size());
  // First selected section must be the closest one to (0, 64, 0).
  const auto &first = mesh.sections[qSecs[0]];
  CHECK(first.center.x < 16.0f && first.center.y < 80.0f && first.center.z < 16.0f);

  // Far away: all sections culled cleanly (overall bounding-box outline still exists in mesh.lines).
  selectVisibleSections(mesh.sections, {500.0f, 64.0f, 500.0f}, 96.0f, 48.0f, 32768, 24576, qSecs, lSecs);
  CHECK(qSecs.empty() && lSecs.empty() && mesh.lines.size() == 12);

  std::printf("mesh benchmark: 131k cells (98k quads, 196k lines, %zu sections) built in %lld ms\n",
              mesh.sections.size(), static_cast<long long>(buildMs));
}

}  // namespace

int main() {
  captureRoundTrip();
  unloadedChunks();
  limits();
  materials();
  meshSectionsAndBudget();
  if (failures) {
    std::printf("%d failures\n", failures);
    return 1;
  }
  std::printf("capture tests passed\n");
  return 0;
}
