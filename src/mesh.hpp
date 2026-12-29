#pragma once

#include "mcstructure.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace bematica {

class TextureResolver;

// Faces kept in one mesh. Bounds memory (~100 MB at the cap); a bigger structure loses its high-X side, see `truncated`.
constexpr size_t kMaxMeshQuads = 800000;

struct Vec3f {
  float x, y, z;
};

struct Quad {
  Vec3f v[4];
  float r, g, b;
  float opacity = 1.0f;  // untextured faces only, textured sprites have their own alpha
};

struct Line {
  Vec3f a, b;
};

struct BlockCell {
  int x, y, z;      // world block position
  int32_t palette;  // index into the structure palette
  uint32_t quadStart, quadCount;  // exposed faces to suppress only when this model was drawn
  bool packModel = false;
};

// Texture coordinates of one Quad, same corner order. u < 0: the face has no texture, draw its tint.
struct QuadUv {
  float uv[4][2];
  float shade;  // brightness of the face by its direction, like the game's own
  bool tint = false;  // multiply grayscale textures by the block colour
};

struct MeshSection {
  Vec3f center{};
  uint32_t quadStart = 0, quadCount = 0;
  uint32_t lineStart = 0, lineCount = 0;
};

// Native cache sections follow the world grid, while box sections follow the structure.
// One box section can straddle several native sections with different draw results.
struct NativeCoverage {
  std::vector<uint8_t> covered;

  void reset(size_t count) { covered.assign(count, 0); }
  void mark(const BlockCell &b) { std::fill_n(covered.begin() + b.quadStart, b.quadCount, 1); }
  size_t missing(const MeshSection &sec) const {
    auto first = covered.begin() + sec.quadStart;
    return std::count(first, first + sec.quadCount, 0);
  }
};

struct HologramMesh {
  uint64_t generation = 0;        // unique per built mesh, so cached GPU copies can tell meshes apart
  bool textured = false;          // built with a TextureResolver: `uvs` is parallel to `quads`
  bool truncated = false;         // hit `maxQuads`, part of the structure is missing
  bool hasOutlines = true;        // true when `blockLines` was populated
  std::vector<QuadUv> uvs;
  std::vector<Quad> quads;        // block faces, world coordinates (contiguous per section)
  std::vector<Line> lines;        // outline of the whole structure
  // The native item tessellator can omit components or centre them like inventory items.
  // Draw those from the shaped mesh alongside the native full blocks.
  std::vector<BlockCell> blocks;
  std::unordered_set<uint64_t> extensionArms;  // visible only, for blue brackets and inspection
  std::vector<BlockCell> models;  // pack-skinned block entities, never submitted to the block tessellator
  std::vector<BlockCell> parts;   // the non-cube blocks, native only when the world tessellator is available
  std::array<int, 3> origin{};    // world position the mesh was built at
  std::vector<Line> blockLines;   // edges of those blocks (shared edges once), for the outline style (contiguous per section)
  std::vector<MeshSection> sections;  // 16^3 spatial sections into `quads` and `blockLines`
};

struct View {
  int rotation = 0;     // quarter turns clockwise seen from above, 0..3
  bool mirror = false;  // flip along X before rotating
  enum class Layers { All, Single, UpTo, From } layers = Layers::All;
  int layer = 0;        // 0-based slice coordinate (Y/X/Z) or material index
  enum class SliceBy { Y, X, Z, Material } sliceBy = SliceBy::Y;
  std::string layerMaterial{};  // bare block name (without "minecraft:") when sliceBy == Material
  bool operator==(const View &) const = default;
};

inline std::string_view bareBlockName(std::string_view name) {
  return name.starts_with("minecraft:") ? name.substr(10) : name;
}

// Size of the structure after rotation (x and z swap on quarter turns).
std::array<int, 3> viewSize(const Structure &s, const View &v);

// Non-empty, non-piston-arm block names in `s`, ordered most-used first (same order as countMaterials).
std::vector<std::string> sliceMaterials(const Structure &s);

// Number of slices along the active slice axis (or unique materials when slicing by Material).
int sliceCount(const Structure &s, const View &v);

// Inclusive structure-local index ranges covered by the spatial slice (full structure for All / Material).
struct SliceBounds {
  int x0 = 0, x1 = -1, y0 = 0, y1 = -1, z0 = 0, z1 = -1;
  bool empty() const { return x0 > x1 || y0 > y1 || z0 > z1; }
};
SliceBounds sliceBounds(const Structure &s, const View &view);

// Precomputed slice predicate for a (Structure, View) pair so per-cell checks stay O(1) in Material mode.
struct SliceFilter {
  View::Layers layers = View::Layers::All;
  View::SliceBy sliceBy = View::SliceBy::Y;
  int layer = 0;
  std::vector<uint8_t> paletteShown;  // indexed by palette entry when sliceBy == Material && layers != All

  bool isAll() const { return layers == View::Layers::All; }
  bool showsCoord(int wx, int wy, int wz) const;
  bool showsPalette(int32_t pal) const;
};
SliceFilter makeSliceFilter(const Structure &s, const View &view);

// Number of non-empty, non-piston-arm cells in `s` shown by `view`.
size_t countWanted(const Structure &s, const View &view);

// Faces between two shown blocks are hidden, so only the outer shell of each solid area is drawn.
// Blocks are tinted by name so different materials are easy to tell apart. `origin` is the world
// position of the transformed structure's minimum corner.
// `placed` (optional) holds world positions (packWorld) already built correctly; those blocks are left out entirely.
// `textures` (optional) also fills `uvs`: the block's own texture on every face, turned to match the rotated / mirrored view.
HologramMesh buildMesh(const Structure &s, std::array<int, 3> origin, const View &view, size_t maxQuads,
                       const std::unordered_set<uint64_t> *placed = nullptr, const TextureResolver *textures = nullptr,
                       bool buildOutlines = true, const std::unordered_set<uint64_t> *dry = nullptr);

// Tessellator colours are ABGR; the ghost material reads its opacity from the vertex alpha.
inline uint32_t withAlpha(uint32_t abgr, float alpha) {
  return (abgr & 0x00FFFFFFu) | (static_cast<uint32_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f) << 24);
}

inline bool isWater(const std::string &name) { return name == "minecraft:water" || name == "minecraft:flowing_water"; }

// The game's water texture is grey and gets its blue from the biome. Vertices that came without a tint get the default
// water colour here, keeping their shading; anything already coloured is left alone.
inline uint32_t tintWater(uint32_t abgr) {
  const uint32_t r = abgr & 255, g = abgr >> 8 & 255, b = abgr >> 16 & 255;
  if (std::max({r, g, b}) - std::min({r, g, b}) > 8) return abgr;
  return (abgr & 0xFF000000u) | (b * 0xF5 / 255) << 16 | (g * 0xAF / 255) << 8 | r * 0x44 / 255;
}

// Picks nearest sections within `quadRadius` / `lineRadius` (plus section half-diagonal) up to the per-frame
// quad/line budgets, so huge schematics stay smooth instead of submitting hundreds of draw calls every frame.
void selectVisibleSections(const std::vector<MeshSection> &sections, const Vec3f &cam, float quadRadius, float lineRadius,
                           size_t maxQuads, size_t maxLines, std::vector<uint32_t> &quadSections,
                           std::vector<uint32_t> &lineSections, const NativeCoverage *native = nullptr);

inline uint64_t packWorld(int x, int y, int z) {
  return (static_cast<uint64_t>(static_cast<uint32_t>(x) & 0x1FFFFF) << 42) |
         (static_cast<uint64_t>(static_cast<uint32_t>(y) & 0x1FFFFF) << 21) | (static_cast<uint32_t>(z) & 0x1FFFFF);
}

inline std::array<int, 3> unpackWorld(uint64_t v) {
  const auto signed21 = [](uint64_t f) { return static_cast<int>(f & 0x100000 ? static_cast<int64_t>(f) - 0x200000 : static_cast<int64_t>(f)); };
  return {signed21(v >> 42), signed21((v >> 21) & 0x1FFFFF), signed21(v & 0x1FFFFF)};
}

// The arm of an extended piston. No item places it: the piston pushes it out by itself once it is powered, so it is only
// drawn, as part of its piston, and never wanted or counted.
inline constexpr char kExtensionArmLabel[] = "Extension arm";
inline bool isPistonArm(const std::string &name) { return name.ends_with("piston_arm_collision"); }

// Palette index the structure wants at a world block, or -1 when the block is outside the structure,
// hidden by the layer view, a piston's arm, or air / structure void. `wantsAir` (optional) tells a visible cell the structure
// explicitly wants empty (an air entry) from the other -1 cases.
int32_t expectedAt(const Structure &s, std::array<int, 3> origin, const View &view, std::array<int, 3> world,
                   bool *wantsAir = nullptr);
// Reuses a precomputed SliceFilter inside per-cell loops.
int32_t expectedAt(const Structure &s, std::array<int, 3> origin, const View &view, const SliceFilter &filter,
                   std::array<int, 3> world, bool *wantsAir = nullptr);

// Palette index of the water sharing that cell with its block (layer 1), or -1.
int32_t waterAt(const Structure &s, std::array<int, 3> origin, const View &view, const SliceFilter &filter,
                std::array<int, 3> world);

}  // namespace bematica
