#include "mesh.hpp"
#include "texresolve.hpp"

#include <cassert>
#include <cstdio>

using namespace bematica;

static BlockState block(std::string name, const char *key = nullptr, nbt::Tag value = {}) {
  BlockState b{"minecraft:" + name, nbt::makeCompound()};
  if (key) nbt::put(b.states, key, value);
  return b;
}

static HologramMesh single(const BlockState &b, View v = {}) {
  Structure s;
  s.size = {1, 1, 1};
  s.palette = {b};
  s.layers[0] = {0};
  // Missing atlas entries must still produce visible tinted geometry.
  TextureAtlas empty;
  TextureResolver resolver(empty);
  auto m = buildMesh(s, {}, v, 100, nullptr, &resolver);
  assert(m.blocks.empty() && m.partialQuads.size() == m.quads.size() && !m.quads.empty() && m.uvs.size() == m.quads.size());
  assert(m.sections.size() == 1 && m.sections.front().quadCount == m.quads.size());
  for (const auto &uv : m.uvs) assert(uv.uv[0][0] < 0);
  return m;
}

// Distance from the support plane, in the outward direction.
static void checkMount(const HologramMesh &m, Face facing, float depth) {
  auto distance = [&](Vec3f v) {
    switch (facing) {
    case Face::Down: return 1 - v.y;
    case Face::Up: return v.y;
    case Face::North: return 1 - v.z;
    case Face::South: return v.z;
    case Face::West: return 1 - v.x;
    case Face::East: return v.x;
    }
    return -1.0f;
  };
  assert(m.quads.size() == 6 && m.blockLines.size() == 12);
  int flush = 0;
  for (const auto &q : m.quads) {
    int touching = 0;
    for (auto v : q.v) {
      assert(distance(v) == 0 || distance(v) == depth / 16);
      touching += distance(v) == 0;
    }
    flush += touching == 4;
  }
  assert(flush == 1);
  for (auto l : m.blockLines)
    for (auto v : {l.a, l.b}) assert(distance(v) == 0 || distance(v) == depth / 16);
}

int main() {
  constexpr Face faces[] = {Face::Down, Face::Up, Face::North, Face::South, Face::West, Face::East};
  constexpr const char *dirs[] = {"down_east_west", "up_north_south", "north", "south", "west", "east"};
  for (int f = 0; f < 6; ++f) {
    auto button = block("stone_button", "facing_direction", nbt::makeInt(nbt::Type::Int, f));
    for (int r = 0; r < 4; ++r)
      for (bool mirror : {false, true})
        checkMount(single(button, View{r, mirror}), worldFace(faces[f], r, mirror), 2);
    nbt::put(button.states, "button_pressed_bit", nbt::makeInt(nbt::Type::Byte, 1));
    checkMount(single(button), faces[f], 1);
    checkMount(single(block("lever", "lever_direction", nbt::makeString(dirs[f]))), faces[f], 6);
    if (f >= 2)
      checkMount(single(block("redstone_torch", "torch_facing_direction", nbt::makeString(dirs[f]))), faces[f ^ 1], 4);
  }
  checkMount(single(block("oak_button", "minecraft:facing_direction", nbt::makeString("east"))), Face::East, 2);
  checkMount(single(block("unlit_redstone_torch")), Face::Up, 10);
  checkMount(single(block("copper_torch", "torch_facing_direction", nbt::makeString("west"))), Face::East, 4);
  checkMount(single(block("tripwire_hook", "direction", nbt::makeInt(nbt::Type::Int, 3))), Face::East, 6);
  for (int r = 0; r < 4; ++r)
    for (bool mirror : {false, true}) {
      checkMount(single(block("lever", "lever_direction", nbt::makeString("north")), View{r, mirror}),
                 worldFace(Face::North, r, mirror), 6);
      checkMount(single(block("redstone_torch", "torch_facing_direction", nbt::makeString("south")), View{r, mirror}),
                 worldFace(Face::North, r, mirror), 4);
    }
  for (auto name : {"powered_repeater", "unpowered_repeater", "powered_comparator", "unpowered_comparator"})
    checkMount(single(block(name)), Face::Up, 2);
  for (auto name : {"daylight_detector", "daylight_detector_inverted"})
    checkMount(single(block(name)), Face::Up, 6);
  for (auto name : {"redstone_wire", "redstone_dust", "rail", "golden_rail", "activator_rail", "detector_rail",
                    "stone_pressure_plate", "oak_pressure_plate", "wooden_pressure_plate",
                    "heavy_weighted_pressure_plate", "light_weighted_pressure_plate", "trip_wire", "tripwire"}) {
    auto m = single(block(name));
    assert(m.quads.size() == 1 && m.blockLines.size() == 4);
    for (auto v : m.quads[0].v) assert(v.y > 0 && v.y <= 1.0f / 16);
  }

  // A full block surrounded by wiring still needs all its faces.
  for (auto name : {"observer", "piston", "sticky_piston", "redstone_block", "redstone_lamp", "dispenser", "dropper"}) {
    Structure s;
    s.size = {3, 3, 3};
    s.palette = {block(name), block("redstone_wire")};
    s.layers[0].assign(27, 1);
    s.layers[0][13] = 0;
    auto m = buildMesh(s, {}, {}, 100);
    assert(m.quads.size() == 26 + 6 && m.blocks.size() == 1 && m.partialQuads.size() == 26);
    for (auto i : m.partialQuads) assert(i < 13 || i >= 19);
  }
  std::puts("redstone_test: all passed");
}
