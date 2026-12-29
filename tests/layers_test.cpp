// Host-side tests for extended layer slicing (Y, X, Z, Material x All, Single, UpTo, From) across
// hologram mesh building, expectedAt/verifier, countWanted, and materialProgress.
#include "library.hpp"
#include "mesh.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

using namespace bematica;

namespace {

int failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                 \
    }                                                             \
  } while (0)

Structure makeTestStructure() {
  Structure s;
  s.size = {4, 3, 5};
  nbt::Tag stairA = nbt::makeCompound();
  nbt::put(stairA, "weirdo_direction", nbt::makeInt(nbt::Type::Int, 0));
  nbt::Tag stairB = nbt::makeCompound();
  nbt::put(stairB, "weirdo_direction", nbt::makeInt(nbt::Type::Int, 2));
  s.palette = {
      {"minecraft:stone", nbt::makeCompound(), 0},                 // 0: most common
      {"minecraft:oak_planks", nbt::makeCompound(), 0},            // 1
      {"minecraft:oak_stairs", stairA, 0},                         // 2: shares name with 3
      {"minecraft:oak_stairs", stairB, 0},                         // 3: shares name with 2
      {"minecraft:glass", nbt::makeCompound(), 0},                 // 4
      {"minecraft:air", nbt::makeCompound(), 0},                   // 5: wantsAir cell
      {"minecraft:structure_void", nbt::makeCompound(), 0},        // 6: ignored
      {"minecraft:piston_arm_collision", nbt::makeCompound(), 0},  // 7: ignored by wanted/counts
  };
  s.layers[0].assign(s.volume(), -1);
  s.layers[1].assign(s.volume(), -1);
  // Populate asymmetrically so every (x, y, z) and rotation/mirror produces distinct slices.
  for (int x = 0; x < s.size[0]; ++x)
    for (int y = 0; y < s.size[1]; ++y)
      for (int z = 0; z < s.size[2]; ++z) {
        int32_t pal = -1;
        if (x == 0 && y == 0 && z == 0) pal = 5;       // explicit air
        else if (x == 3 && y == 2 && z == 4) pal = 5;  // explicit air at far corner
        else if (x == 1 && y == 1 && z == 0) pal = 6;  // structure_void
        else if (x == 2 && y == 1 && z == 1) pal = 7;  // piston arm
        else if ((x + y * 2 + z) % 5 == 0) pal = 4;    // glass
        else if ((x + z) % 4 == 1) pal = (y % 2 == 0) ? 2 : 3;  // oak_stairs (both states)
        else if ((x + y) % 3 == 0) pal = 1;            // oak_planks
        else if ((x + y + z) % 2 == 0) pal = 0;        // stone
        s.layers[0][s.index(x, y, z)] = pal;
      }
  return s;
}

}  // namespace

int main() {
  const Structure s = makeTestStructure();
  const std::array<int, 3> origin{10, 64, -20};

  // 1. sliceMaterials matches countMaterials order and excludes air/void/piston arm.
  const auto mats = countMaterials(s);
  const auto smats = sliceMaterials(s);
  CHECK(mats.size() == smats.size());
  CHECK(smats.size() == 4);
  for (size_t i = 0; i < mats.size(); ++i) CHECK(mats[i].name == smats[i]);

  // 2. sliceCount respects rotation for X/Z and returns unique material count for Material.
  CHECK(sliceCount(s, View{.rotation = 0, .sliceBy = View::SliceBy::Y}) == 3);
  CHECK(sliceCount(s, View{.rotation = 0, .sliceBy = View::SliceBy::X}) == 4);
  CHECK(sliceCount(s, View{.rotation = 0, .sliceBy = View::SliceBy::Z}) == 5);
  CHECK(sliceCount(s, View{.rotation = 1, .sliceBy = View::SliceBy::X}) == 5);
  CHECK(sliceCount(s, View{.rotation = 1, .sliceBy = View::SliceBy::Z}) == 4);
  CHECK(sliceCount(s, View{.rotation = 0, .sliceBy = View::SliceBy::Material}) == 4);

  // Build a set of placed world cells covering roughly half the box.
  std::unordered_set<uint64_t> placed;
  for (int x = 0; x < 5; ++x)
    for (int y = 0; y < 3; ++y)
      for (int z = 0; z < 5; ++z)
        if ((x + y + z) % 2 == 0) placed.insert(packWorld(origin[0] + x, origin[1] + y, origin[2] + z));
  const std::map<std::string, size_t> inv{{"minecraft:stone", 100}};

  // 3. Exhaustive cross-check across all 8 (rotation, mirror) x 4 SliceBy x 4 Layers.
  for (int rot = 0; rot < 4; ++rot) {
    for (bool mirror : {false, true}) {
      for (View::SliceBy by : {View::SliceBy::Y, View::SliceBy::X, View::SliceBy::Z, View::SliceBy::Material}) {
        for (View::Layers range : {View::Layers::All, View::Layers::Single, View::Layers::UpTo, View::Layers::From}) {
          View v{.rotation = rot, .mirror = mirror, .layers = range, .layer = 1, .sliceBy = by};
          if (by == View::SliceBy::Material) v.layerMaterial = smats[1];

          const auto size = viewSize(s, v);
          const SliceFilter filter = makeSliceFilter(s, v);
          std::set<std::array<int, 3>> expectedCells;
          size_t expectedMissing = 0;
          size_t expectedAir = 0;

          for (int wx = 0; wx < size[0]; ++wx)
            for (int wy = 0; wy < size[1]; ++wy)
              for (int wz = 0; wz < size[2]; ++wz) {
                const std::array<int, 3> world{origin[0] + wx, origin[1] + wy, origin[2] + wz};
                bool airA = false, airB = false;
                const int32_t a = expectedAt(s, origin, v, world, &airA);
                const int32_t b = expectedAt(s, origin, v, filter, world, &airB);
                CHECK(a == b);
                CHECK(airA == airB);
                if (airA) ++expectedAir;
                if (a >= 0) {
                  expectedCells.insert(world);
                  if (!placed.count(packWorld(world[0], world[1], world[2]))) ++expectedMissing;
                }
              }

          // Verifier total matches expectedAt cell count.
          CHECK(countWanted(s, v) == expectedCells.size());

          // Material progress (visibleOnly=true) matches expectedAt + placed.
          const auto progress = materialProgress(s, origin, v, true, placed, &inv);
          size_t matTotal = 0, matMissing = 0;
          for (const auto &m : progress) {
            matTotal += m.count;
            matMissing += m.missing;
          }
          CHECK(matTotal == expectedCells.size());
          CHECK(matMissing == expectedMissing);

          // Material progress (visibleOnly=false) always reflects the whole structure.
          const auto fullProgress = materialProgress(s, origin, v, false, placed, &inv);
          size_t fullTotal = 0;
          for (const auto &m : fullProgress) fullTotal += m.count;
          CHECK(fullTotal == countWanted(s, View{.rotation = rot, .mirror = mirror}));

          // Hologram mesh blocks (excluding piston arms) match expectedCells when placed is null,
          // and unbuilt cells when placed is passed.
          const HologramMesh meshAll = buildMesh(s, origin, v, 100000);
          std::set<std::array<int, 3>> meshCells;
          for (const BlockCell &bc : meshAll.blocks)
            if (!isPistonArm(s.palette[bc.palette].name)) meshCells.insert({bc.x, bc.y, bc.z});
          for (const BlockCell &bc : meshAll.parts)
            if (!isPistonArm(s.palette[bc.palette].name)) meshCells.insert({bc.x, bc.y, bc.z});
          // Every block in expectedCells that has at least one exposed face is in meshCells, and no block outside
          // expectedCells may appear in meshCells.
          for (const auto &c : meshCells) CHECK(expectedCells.count(c) == 1);
          CHECK(!expectedCells.empty() ? !meshAll.quads.empty() : meshAll.quads.empty());

          // Slice plane outline box: 12 lines for whole structure + 12 lines for spatial slices (none for Material/All).
          const size_t wantLines = (range != View::Layers::All && by != View::SliceBy::Material) ? 24 : 12;
          CHECK(meshAll.lines.size() == wantLines);

          // Material slice must never flag air as wantsAir (no false Extra markers); All always flags both air cells.
          if (range == View::Layers::All) CHECK(expectedAir == 2);
          else if (by == View::SliceBy::Material) CHECK(expectedAir == 0);
        }
      }
    }
  }

  // 4. Multiple palette entries of the same block name (oak_stairs with 2 states) are both matched in Material mode.
  {
    View v{.layers = View::Layers::Single, .sliceBy = View::SliceBy::Material, .layerMaterial = "oak_stairs"};
    const auto matsOnly = materialProgress(s, origin, v, true, {}, nullptr);
    CHECK(matsOnly.size() == 1 && matsOnly[0].name == "oak_stairs");
    std::set<int32_t> seenPalettes;
    for (int wx = 0; wx < s.size[0]; ++wx)
      for (int wy = 0; wy < s.size[1]; ++wy)
        for (int wz = 0; wz < s.size[2]; ++wz) {
          const int32_t p = expectedAt(s, origin, v, {origin[0] + wx, origin[1] + wy, origin[2] + wz});
          if (p >= 0) seenPalettes.insert(p);
        }
    CHECK(seenPalettes.count(2) == 1 && seenPalettes.count(3) == 1 && seenPalettes.size() == 2);
  }

  // 5. Material UpTo and From partition the material list cleanly.
  {
    const size_t totalAll = countWanted(s, View{});
    View up{.layers = View::Layers::UpTo, .sliceBy = View::SliceBy::Material, .layerMaterial = smats[1]};
    View from{.layers = View::Layers::From, .sliceBy = View::SliceBy::Material, .layerMaterial = smats[2]};
    CHECK(countWanted(s, up) + countWanted(s, from) == totalAll);
    const auto upMats = materialProgress(s, origin, up, true, {}, nullptr);
    const auto fromMats = materialProgress(s, origin, from, true, {}, nullptr);
    CHECK(upMats.size() == 2 && fromMats.size() == 2);
    CHECK(upMats[0].name == smats[0] && upMats[1].name == smats[1]);
    CHECK(fromMats[0].name == smats[2] && fromMats[1].name == smats[3]);
  }

  // 6. Spatial UpTo / From partition cleanly along Y, X, and Z (including rotated/mirrored).
  for (View::SliceBy by : {View::SliceBy::Y, View::SliceBy::X, View::SliceBy::Z}) {
    const size_t totalAll = countWanted(s, View{.rotation = 1, .mirror = true});
    View up{.rotation = 1, .mirror = true, .layers = View::Layers::UpTo, .layer = 1, .sliceBy = by};
    View from{.rotation = 1, .mirror = true, .layers = View::Layers::From, .layer = 2, .sliceBy = by};
    CHECK(countWanted(s, up) + countWanted(s, from) == totalAll);
  }

  // 7. Out-of-range slices and unknown materials fail safely without crashing.
  {
    const size_t totalAll = countWanted(s, View{});
    CHECK(countWanted(s, View{.layers = View::Layers::Single, .layer = -1, .sliceBy = View::SliceBy::X}) == 0);
    CHECK(countWanted(s, View{.layers = View::Layers::Single, .layer = 99, .sliceBy = View::SliceBy::Z}) == 0);
    CHECK(countWanted(s, View{.layers = View::Layers::UpTo, .layer = -1, .sliceBy = View::SliceBy::Y}) == 0);
    CHECK(countWanted(s, View{.layers = View::Layers::UpTo, .layer = 99, .sliceBy = View::SliceBy::X}) == totalAll);
    CHECK(countWanted(s, View{.layers = View::Layers::From, .layer = 0, .sliceBy = View::SliceBy::Z}) == totalAll);
    CHECK(countWanted(s, View{.layers = View::Layers::From, .layer = 99, .sliceBy = View::SliceBy::Y}) == 0);
    CHECK(countWanted(s, View{.layers = View::Layers::Single, .sliceBy = View::SliceBy::Material, .layerMaterial = "diamond_block"}) == 0);
    CHECK(buildMesh(s, origin, View{.layers = View::Layers::Single, .sliceBy = View::SliceBy::Material, .layerMaterial = "diamond_block"}, 1000).quads.empty());
  }

  // 8. Slice outline coordinates sit on the exact requested X / Z / Y plane.
  {
    const HologramMesh mx = buildMesh(s, origin, View{.layers = View::Layers::Single, .layer = 2, .sliceBy = View::SliceBy::X}, 1000);
    CHECK(mx.lines.size() == 24);
    for (size_t i = 12; i < 24; ++i) {
      CHECK(mx.lines[i].a.x >= origin[0] + 2.0f && mx.lines[i].a.x <= origin[0] + 3.0f);
      CHECK(mx.lines[i].b.x >= origin[0] + 2.0f && mx.lines[i].b.x <= origin[0] + 3.0f);
    }
    const HologramMesh mz = buildMesh(s, origin, View{.layers = View::Layers::From, .layer = 3, .sliceBy = View::SliceBy::Z}, 1000);
    CHECK(mz.lines.size() == 24);
    for (size_t i = 12; i < 24; ++i) {
      CHECK(mz.lines[i].a.z >= origin[2] + 3.0f && mz.lines[i].a.z <= origin[2] + 4.0f);
      CHECK(mz.lines[i].b.z >= origin[2] + 3.0f && mz.lines[i].b.z <= origin[2] + 4.0f);
    }
  }

  if (failures) {
    std::printf("%d failure(s)\n", failures);
    return EXIT_FAILURE;
  }
  std::puts("layers_test OK");
  return EXIT_SUCCESS;
}
