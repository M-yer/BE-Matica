#include "textured.hpp"
#include "library.hpp"

#include <cassert>
#include <cstdio>

using namespace bematica;

static BlockState block(const char *name) {
  return {std::string("minecraft:") + name, nbt::makeCompound()};
}

int main() {
  for (auto name : {"brewing_stand", "hopper", "cauldron", "water_cauldron", "flower_pot", "lantern",
                    "soul_lantern", "chain", "iron_chain", "end_rod", "candle", "red_candle", "anvil",
                    "damaged_anvil", "bell", "grindstone", "lectern", "enchanting_table", "standing_sign",
                    "oak_wall_sign", "spruce_hanging_sign", "standing_banner", "wall_banner", "skull",
                    "skeleton_skull", "player_head", "bed", "blue_bed", "chest", "ender_chest", "trapped_chest"}) {
    Structure s;
    s.size = {2, 1, 1};
    s.palette = {block(name), block("stone")};
    s.layers[0] = {0, 1};
    auto m = buildMesh(s, {}, View{1, true}, 12);
    assert(m.quads.size() == 12 && m.blocks.size() == 1);
    assert(m.blocks[0].palette == 1 && m.blocks[0].quadStart == 6 && m.blocks[0].quadCount == 6);
    Vec3f lo{2, 2, 2}, hi{};
    for (int i = 0; i < 6; ++i)
      for (auto v : m.quads[i].v) {
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
      }
    const float volume = (hi.x - lo.x) * (hi.y - lo.y) * (hi.z - lo.z);
    assert(volume > 0 && volume < 1);
    if (s.palette[0].name == "minecraft:brewing_stand") assert(lo.y == 0 && hi.y == 14.0f / 16);
  }

  auto extent = [](BlockState b) {
    Structure s;
    s.size = {1, 1, 1};
    s.palette = {std::move(b)};
    s.layers[0] = {0};
    Vec3f lo{2, 2, 2}, hi{};
    for (auto &q : buildMesh(s, {}, {}, 12).quads)
      for (auto v : q.v) {
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
      }
    return std::pair{lo, hi};
  };
  for (auto [dir, alongX] : {std::pair{"north", false}, {"south", false}, {"east", true}, {"west", true}}) {
    auto anvil = block("anvil");
    anvil.states.keys.push_back("minecraft:cardinal_direction");
    anvil.states.items.push_back(nbt::makeString(dir));
    auto [lo, hi] = extent(anvil);
    assert((hi.x - lo.x == 1) == alongX && (hi.z - lo.z == 1) == !alongX);
  }
  assert(extent(block("stone_button")).first.y == 0);  // no facing stored: sits on the floor

  // A single local section crosses x=0. Only its first cell has a native model this frame.
  Structure s;
  s.size = {101, 1, 1};
  s.palette = {block("stone"), block("unknown_actor"), block("brewing_stand"), block("air")};
  s.layers[0].assign(101, 3);
  s.layers[0][0] = s.layers[0][4] = s.layers[0][100] = 0;
  s.layers[0][2] = 1;
  s.layers[0][6] = 2;
  auto m = buildMesh(s, {-1, 0, 0}, {}, 100);
  assert(m.sections.size() == 2 && m.blocks.size() == 4);
  textured::EmptyModels empty;
  empty.begin(m.generation);
  NativeCoverage native;
  native.reset(m.quads.size());
  if (empty.emitted(0, 0, 24)) native.mark(m.blocks[0]);
  if (empty.emitted(1, 24, 24)) native.mark(m.blocks[1]);
  empty.begin(m.generation);
  assert(empty.ids.contains(1) && !empty.ids.contains(0));
  assert(native.missing(m.sections[0]) == 18 && native.missing(m.sections[1]) == 6);
  std::vector<uint32_t> faces, lines;
  auto select = [&](size_t budget) {
    selectVisibleSections(m.sections, {}, 96, 48, budget, 0, faces, lines, &native);
  };
  select(18);
  assert(faces.size() == 1 && faces[0] == 0);
  select(19);  // covered faces must not consume the budget before the section beyond 96
  assert(faces.size() == 2 && faces[1] == 1);
  native.mark(m.blocks[2]);
  native.mark(m.blocks[3]);
  select(100);
  assert(faces.size() == 1 && native.missing(m.sections[0]) == 12);
  native.reset(m.quads.size());
  select(100);
  assert(faces.size() == 2 && native.missing(m.sections[0]) == 24);
  empty.begin(m.generation + 1);
  assert(empty.ids.empty());

  // Non-cubes are listed apart from the cubes, with their faces, for the world tessellator.
  Structure mixed;
  mixed.size = {2, 1, 1};
  mixed.palette = {block("stone"), block("golden_rail")};
  mixed.layers[0] = {0, 1};
  auto both = buildMesh(mixed, {10, 20, 30}, {}, 100);
  assert((both.origin == std::array{10, 20, 30}) && both.blocks.size() == 1 && both.parts.size() == 1);
  assert(both.parts[0].x == 11 && both.parts[0].palette == 1 && both.parts[0].quadCount == 1 && both.parts[0].quadStart == 6);

  // Stone walled in by see-through blocks must stay; walled in by stone it is hidden.
  for (auto [around, shown] : {std::pair{"iron_bars", true}, {"white_stained_glass", true}, {"oak_stairs", true}, {"oak_slab", true},
                               {"red_carpet", true}, {"dirt", false}}) {
    Structure box;
    box.size = {3, 3, 3};
    box.palette = {block(around), block("stone")};
    box.layers[0].assign(27, 0);
    box.layers[0][13] = 1;
    auto b = buildMesh(box, {}, {}, 1000);
    assert(std::any_of(b.blocks.begin(), b.blocks.end(), [](auto &c) { return c.palette == 1; }) == shown);
  }
  // A piston's arm is drawn until its piston is there, and is never a block to place.
  {
    Structure p;
    p.size = {1, 2, 1};
    p.palette = {block("sticky_piston"), block("sticky_piston_arm_collision")};
    for (auto &b : p.palette) nbt::put(b.states, "facing_direction", nbt::makeInt(nbt::Type::Int, 0));
    p.layers[0] = {1, 0};  // arm below the piston
    const auto hasArm = [&](const std::unordered_set<uint64_t> &placed) {
      const auto m = buildMesh(p, {}, {}, 1000, &placed);
      const auto arm = [](auto &c) { return c.palette == 1; };
      assert(std::none_of(m.blocks.begin(), m.blocks.end(), arm) && std::none_of(m.parts.begin(), m.parts.end(), arm));
      assert(m.quads.size() == (placed.empty() ? 6u : 0u));
      return m.extensionArms.contains(packWorld(0, 0, 0));
    };
    assert(std::string_view(kExtensionArmLabel) == "Extension arm");
    assert(hasArm({}) && !hasArm({packWorld(0, 1, 0)}));
    assert(expectedAt(p, {}, {}, {0, 0, 0}) == -1 && expectedAt(p, {}, {}, {0, 1, 0}) == 0);
    assert(countMaterials(p).size() == 1);
    assert(needsFloor(block("redstone_wire")) && needsFloor(block("golden_rail")) && needsFloor(block("red_carpet")));
    assert(!needsFloor(block("sticky_piston")) && !needsFloor(block("stone_button")));
    auto button = block("stone_button");
    nbt::put(button.states, "facing_direction", nbt::makeInt(nbt::Type::Int, 1));
    assert(needsFloor(button));
  }
  // The outline of iron bars is a post, not a full block.
  assert(extent(block("iron_bars")).first.x == 7.0f / 16 && extent(block("oak_slab")).second.y == 0.5f);

  // A 400k-face build (Hitman's castle has 316k) must keep its far X side; the old 200k cap cut it in half.
  Structure big;
  big.size = {160, 64, 14};
  big.palette = {block("stone"), block("air")};
  for (int x = 0; x < 160; ++x)
    for (int y = 0; y < 64; ++y)
      for (int z = 0; z < 14; ++z) big.layers[0].push_back((x + y + z) % 2);
  auto whole = buildMesh(big, {}, {}, kMaxMeshQuads, nullptr, nullptr, false);
  assert(whole.quads.size() == 160 * 64 * 14 / 2 * 6 && !whole.truncated);
  assert(std::any_of(whole.blocks.begin(), whole.blocks.end(), [](auto &b) { return b.x == 159; }));
  assert(buildMesh(big, {}, {}, 200000, nullptr, nullptr, false).truncated);
  // Water sharing a cell with a button (layer 1) survives loading, is drawn in that cell and is wanted there.
  {
    Structure w;
    w.size = {1, 1, 1};
    w.palette = {block("stone_button"), block("water")};
    w.layers[0] = {0};
    w.layers[1] = {1};
    Structure loaded;
    std::string error;
    assert(loadMcstructure(saveMcstructure(w), loaded, error) && loaded.layers[1][0] == 1);
    assert(waterAt(loaded, {}, {}, makeSliceFilter(loaded, {}), {0, 0, 0}) == 1 && expectedAt(loaded, {}, {}, {0, 0, 0}) == 0);
    const auto both = buildMesh(loaded, {}, {}, 100);
    assert(both.quads.size() == 12 && both.parts.size() == 1 && both.parts[0].quadStart == 6);
    const std::unordered_set<uint64_t> built{packWorld(0, 0, 0)};
    assert(buildMesh(loaded, {}, {}, 100, &built).quads.empty());
    assert(buildMesh(loaded, {}, {}, 100, &built, nullptr, true, &built).quads.size() == 6);
  }
  assert(tintWater(0x80FFFFFFu) == 0x80F5AF44u && tintWater(0xFFF5AF44u) == 0xFFF5AF44u);
  assert(withAlpha(0xFF112233u, 0.1f) == 0x1A112233u && withAlpha(0x00112233u, 1.0f) == 0xFF112233u);
  std::puts("fallback_test: all passed");
}
