#include "mesh.hpp"

#include "texresolve.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <unordered_set>
#include <utility>

namespace bematica {
namespace {

bool isEmpty(const std::string &name) {
  return name == "minecraft:air" || name == "minecraft:structure_void";
}

// Palette-local bounds in sixteenths. Only whole cubes occlude their neighbours.
struct Shape {
  Vec3f lo{0, 0, 0}, hi{16, 16, 16};
  bool cube = true, dust = false;

  bool flat() const { return lo.y == hi.y; }
  bool full() const { return lo.x == 0 && lo.y == 0 && lo.z == 0 && hi.x == 16 && hi.y == 16 && hi.z == 16; }
};

// How a block hides the faces around it.
enum class Cover : uint8_t { None, Opaque, SameOnly };  // SameOnly: full but see-through, like glass next to glass

Cover coverOf(std::string_view name, const Shape &shape) {
  if (!shape.cube) return Cover::None;
  if (name.starts_with("minecraft:")) name.remove_prefix(10);
  const auto has = [&](std::string_view s) { return name.find(s) != name.npos; };
  if (name.ends_with("_slab") && !has("double")) return Cover::None;
  for (std::string_view s : {"stairs", "_wall", "fence", "_pane", "_bars", "door", "ladder", "vine", "lichen", "sapling", "_door",
                             "flower", "tulip", "orchid", "dandelion", "poppy", "allium", "bluet", "daisy", "lily", "fern", "bush",
                             "short_grass", "tall_grass", "roots", "fungus", "mushroom", "coral_fan", "seagrass", "kelp", "bamboo",
                             "cactus", "web", "frame", "scaffolding", "campfire", "composter", "conduit", "dripstone", "dripleaf",
                             "piston_arm", "shulker_box", "amethyst_bud", "amethyst_cluster", "lightning_rod", "decorated_pot",
                             "stonecutter", "cake", "wheat", "carrots", "potatoes", "beetroot", "cocoa", "_stem", "reeds", "egg"})
    if (has(s) && !(s == "mushroom" && has("block")) && !(s == "_stem" && (has("crimson") || has("warped") || has("mushroom"))) &&
        !(s == "flower" && has("_block")) && !(s == "web" && has("_block")))
      return Cover::None;
  for (std::string_view s : {"glass", "leaves", "water", "lava", "slime", "honey_block", "beacon", "spawner", "vault", "grate"})
    if (has(s)) return Cover::SameOnly;
  if (name == "ice" || name == "frosted_ice") return Cover::SameOnly;
  return Cover::Opaque;
}

Shape shapeOf(const BlockState &block) {
  std::string_view name = block.name;
  if (name.starts_with("minecraft:")) name.remove_prefix(10);
  else if (name.find(':') != name.npos) return {};
  auto state = [&](const char *key) -> const nbt::Tag & {
    static const nbt::Tag empty;
    if (auto t = block.states.get(key)) return *t;
    if (auto t = block.states.get(std::string("minecraft:") + key)) return *t;
    return empty;
  };
  auto compass = [](std::string_view s) {
    if (s == "north") return 2;
    if (s == "south") return 3;
    if (s == "west") return 4;
    if (s == "east") return 5;
    return s.starts_with("down") ? 0 : 1;
  };
  // facing_direction points away from the support. The near end must touch it.
  auto mounted = [](int facing, float width, float height, float depth) -> Shape {
    const float a = 8 - width / 2, b = 8 - height / 2;
    switch (facing) {
    case 0: return {{a, 16 - depth, b}, {16 - a, 16, 16 - b}, false};
    case 2: return {{a, b, 16 - depth}, {16 - a, 16 - b, 16}, false};
    case 3: return {{a, b, 0}, {16 - a, 16 - b, depth}, false};
    case 4: return {{16 - depth, b, a}, {16, 16 - b, 16 - a}, false};
    case 5: return {{0, b, a}, {depth, 16 - b, 16 - a}, false};
    default: return {{a, 0, b}, {16 - a, depth, 16 - b}, false};
    }
  };
  if (name == "brewing_stand") return mounted(1, 10, 10, 14);
  if (name == "hopper") return mounted(0, 16, 16, 12);
  if (name == "cauldron" || name.ends_with("_cauldron")) return mounted(1, 15, 15, 16);
  if (name == "flower_pot" || name.starts_with("potted_")) return mounted(1, 6, 6, 6);
  if (name == "lantern" || name == "soul_lantern") return mounted(state("hanging").i ? 0 : 1, 6, 6, 9);
  if (name == "chain" || name == "iron_chain" || name.ends_with("copper_chain")) {
    const auto &axis = state("pillar_axis").s;
    return mounted(axis == "x" ? 4 : axis == "z" ? 2 : 1, 3, 3, 16);
  }
  const auto &dir = state("facing_direction");
  const int facing = dir.type == nbt::Type::String ? compass(dir.s) : int(dir.i);
  if (name == "end_rod") return mounted(facing, 4, 4, 16);
  if (name == "candle" || name.ends_with("_candle")) {
    const float width = state("candles").i ? 6 : 2;
    return mounted(1, width, width, 6);
  }
  if (name == "anvil" || name.ends_with("_anvil"))
    return (state("direction").i & 1) || compass(state("minecraft:cardinal_direction").s) >= 4 ? mounted(1, 16, 10, 16) : mounted(1, 10, 16, 16);
  if (name == "bell") return mounted(state("attachment").s == "hanging" ? 0 : 1, 10, 10, 13);
  if (name == "grindstone") return mounted(1, 10, 12, 16);
  if (name == "lectern") return mounted(1, 14, 14, 15);
  if (name == "enchanting_table" || name == "enchantment_table") return mounted(1, 16, 16, 12);
  if (name == "sign" || name.ends_with("_sign") || name == "banner" || name.ends_with("_banner")) {
    const bool banner = name.ends_with("banner");
    if (name.find("wall_") != name.npos) return mounted(facing, 14, banner ? 16 : 8, 2);
    return mounted(name.ends_with("hanging_sign") ? 0 : 1, 14, 2, 16);
  }
  if (name == "skull" || name.ends_with("_skull") || (name.ends_with("_head") && name != "piston_head"))
    return mounted(facing >= 2 ? facing : 1, 8, 8, 8);
  if (name == "bed" || name.ends_with("_bed")) return mounted(1, 16, 16, 9);
  if (name == "chest" || name == "ender_chest" || name == "trapped_chest") return mounted(1, 14, 14, 14);
  if (name.ends_with("_button")) {
    const auto &f = state("facing_direction");
    return mounted(f.type == nbt::Type::String ? compass(f.s) : f.type == nbt::Type::End ? 1 : int(f.i), 6, 4, state("button_pressed_bit").i ? 1 : 2);
  }
  if (name == "lever") {
    const auto &dir = state("lever_direction").s;
    return dir.ends_with("east_west") ? mounted(compass(dir), 8, 6, 6) : mounted(compass(dir), 6, 8, 6);
  }
  if (name == "tripwire_hook") {
    constexpr int facing[] = {3, 4, 2, 5};
    return mounted(facing[state("direction").i & 3], 6, 8, 6);
  }
  if (name == "torch" || name.ends_with("_torch")) {
    // Unlike buttons, torch_facing_direction names the supporting wall.
    const int wall = compass(state("torch_facing_direction").s);
    return wall >= 2 ? mounted(wall ^ 1, 3, 10, 4) : mounted(1, 3, 3, 10);
  }
  if (name == "repeater" || name.ends_with("_repeater") || name == "comparator" || name.ends_with("_comparator"))
    return mounted(1, 16, 16, 2);
  if (name == "daylight_detector" || name == "daylight_detector_inverted")
    return mounted(1, 16, 16, 6);
  // Only the outline and the tinted fallback use these; the game's own model is drawn over them.
  if (name.ends_with("_carpet")) return {{0, 0, 0}, {16, 1, 16}, false};
  if (name == "snow_layer") return {{0, 0, 0}, {16, 2.0f * static_cast<float>(std::clamp<int64_t>(state("height").i, 0, 7) + 1), 16}, false};
  if (name.ends_with("_bars") || name.ends_with("_pane")) return mounted(1, 2, 2, 16);
  if (name.ends_with("_fence") || name == "fence") return mounted(1, 4, 4, 16);
  if (name.ends_with("_wall") && !name.ends_with("_banner_wall")) return mounted(1, 8, 8, 16);
  if (name == "ladder") return mounted(facing, 16, 16, 3);
  if (name.ends_with("_slab") && name.find("double") == name.npos) {
    const bool top = state("vertical_half").s == "top" || state("top_slot_bit").i;
    return {{0, top ? 8.0f : 0.0f, 0}, {16, top ? 16.0f : 8.0f, 16}, true};
  }
  if (name.ends_with("_pressure_plate")) return {{1, 0.5f, 1}, {15, 0.5f, 15}, false};
  const bool dust = name == "redstone_wire" || name == "redstone_dust" || name == "redstone";
  if (dust || name == "rail" || name.ends_with("_rail") || name == "trip_wire" || name == "tripwire")
    return {{0, 0.25f, 0}, {16, 0.25f, 16}, false, dust};
  return {};
}

// Stable pastel color per block name (FNV-1a hash into hue).
void tint(const std::string &name, float &r, float &g, float &b) {
  uint32_t h = 2166136261u;
  for (unsigned char c : name) h = (h ^ c) * 16777619u;
  const float hue = (h % 360) / 60.0f;
  const float x = 1.0f - std::fabs(std::fmod(hue, 2.0f) - 1.0f);
  float rgb[3]{};
  switch (static_cast<int>(hue)) {
  case 0: rgb[0] = 1, rgb[1] = x; break;
  case 1: rgb[0] = x, rgb[1] = 1; break;
  case 2: rgb[1] = 1, rgb[2] = x; break;
  case 3: rgb[1] = x, rgb[2] = 1; break;
  case 4: rgb[0] = x, rgb[2] = 1; break;
  default: rgb[0] = 1, rgb[2] = x; break;
  }
  // Mix toward white so colors stay soft and readable over terrain.
  r = 0.45f + 0.55f * rgb[0];
  g = 0.45f + 0.55f * rgb[1];
  b = 0.45f + 0.55f * rgb[2];
}

// Corners of each face of the unit cube at (x, y, z), counter-clockwise seen from outside.
constexpr int kDir[6][3] = {{0, 1, 0}, {0, -1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
constexpr int kCorner[6][4][3] = {
    {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}},  // up
    {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}},  // down
    {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}},  // north (-z)
    {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}},  // south (+z)
    {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}},  // west (-x)
    {{1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}},  // east (+x)
};

}  // namespace

std::array<int, 3> viewSize(const Structure &s, const View &v) {
  return v.rotation % 2 ? std::array<int, 3>{s.size[2], s.size[1], s.size[0]} : s.size;
}

HologramMesh buildMesh(const Structure &s, std::array<int, 3> origin, const View &view, size_t maxQuads,
                       const std::unordered_set<uint64_t> *placed, const TextureResolver *textures, bool buildOutlines) {
  static std::atomic<uint64_t> generations{0};
  HologramMesh mesh;
  mesh.generation = ++generations;
  mesh.textured = textures != nullptr;
  mesh.hasOutlines = buildOutlines;
  mesh.origin = origin;
  // Rebuilds while building a schematic are nearly the same size: skip the vector regrowth.
  static std::atomic<size_t> lastQuads{0}, lastLines{0};
  mesh.quads.reserve(lastQuads);
  if (textures) mesh.uvs.reserve(lastQuads);
  if (buildOutlines) mesh.blockLines.reserve(lastLines);
  const int sx = s.size[0], sy = s.size[1], sz = s.size[2];
  const int rot = ((view.rotation % 4) + 4) % 4;

  auto shownLayer = [&](int y) {
    switch (view.layers) {
    case View::Layers::Single: return y == view.layer;
    case View::Layers::UpTo: return y <= view.layer;
    default: return true;
    }
  };

  std::vector<uint8_t> solid(s.volume(), 0);
  std::vector<std::array<float, 3>> colors(s.palette.size());
  std::vector<Shape> shapes(s.palette.size());
  std::vector<Cover> covers(s.palette.size());
  std::vector<uint8_t> paletteEmpty(s.palette.size(), 0);
  for (size_t k = 0; k < s.palette.size(); ++k) {
    paletteEmpty[k] = isEmpty(s.palette[k].name) ? 1 : 0;
    shapes[k] = shapeOf(s.palette[k]);
    covers[k] = coverOf(s.palette[k].name, shapes[k]);
  }

  // Texture of a face by palette entry and world face, looked up once.
  struct FaceSlot {
    bool done = false, ok = false;
    FaceTexture tex;
  };
  std::vector<std::array<FaceSlot, 6>> faceSlots(textures ? s.palette.size() : 0);
  auto faceTexture = [&](int32_t palette, Face wf) -> const FaceTexture * {
    FaceSlot &slot = faceSlots[palette][static_cast<int>(wf)];
    if (!slot.done) {
      slot.done = true;
      slot.ok = textures->resolve(s.palette[palette], wf, rot, view.mirror, slot.tex);
    }
    return slot.ok ? &slot.tex : nullptr;
  };
  // RenderDragon can use atlas colours even when it cannot draw GL textures.
  for (size_t k = 0; k < s.palette.size(); ++k) {
    if (paletteEmpty[k]) continue;
    auto &rgb = colors[k];
    if (shapes[k].dust) {
      rgb = {1, 0.1f, 0.1f};
      continue;
    }
    bool sampled = false;
    if (textures) {
      for (Face face : {Face::Up, Face::North, Face::South, Face::West, Face::East, Face::Down}) {
        const auto *ft = faceTexture(k, face);
        if (ft && textures->averageColor(ft->tile, rgb)) {
          sampled = true;
          break;
        }
      }
    }
    if (!sampled) tint(s.palette[k].name, rgb[0], rgb[1], rgb[2]);
  }
  constexpr float kShade[6] = {1.0f, 0.5f, 0.8f, 0.8f, 0.6f, 0.6f};  // up, down, north, south, west, east

  // Precompute the affine transform (mirror then rotation) once so every inner-loop call is two multiplies.
  auto slowToWorld = [&](float x, float y, float z) {
    if (view.mirror) x = sx - x;
    float w = sx, d = sz;
    for (int r = 0; r < rot; ++r) {  // clockwise from above: +x -> +z
      const float nx = d - z, nz = x;
      x = nx, z = nz;
      std::swap(w, d);
    }
    return Vec3f{origin[0] + x, origin[1] + y, origin[2] + z};
  };
  const Vec3f p0 = slowToWorld(0, 0, 0), p1x = slowToWorld(1, 0, 0), p1z = slowToWorld(0, 0, 1);
  const float ox = p0.x, oy = p0.y, oz = p0.z;
  const float ux = p1x.x - ox, uz = p1x.z - oz;
  const float vx = p1z.x - ox, vz = p1z.z - oz;
  const int c0x = static_cast<int>(std::floor(ox + 0.5f * ux + 0.5f * vx));
  const int c0y = origin[1];
  const int c0z = static_cast<int>(std::floor(oz + 0.5f * uz + 0.5f * vz));
  const int iux = static_cast<int>(std::lround(ux)), iuz = static_cast<int>(std::lround(uz));
  const int ivx = static_cast<int>(std::lround(vx)), ivz = static_cast<int>(std::lround(vz));
  auto toWorld = [&](float x, float y, float z) {
    return Vec3f{ox + ux * x + vx * z, oy + y, oz + uz * x + vz * z};
  };
  auto cellOf = [&](int x, int y, int z) -> std::array<int, 3> {
    return {c0x + iux * x + ivx * z, c0y + y, c0z + iuz * x + ivz * z};
  };

  const bool hasPlaced = placed && !placed->empty();
  const auto &layer0 = s.layers[0];
  // An arm goes with its piston, the one next to it on the arm's axis.
  auto pistonPlaced = [&](int x, int y, int z, const BlockState &arm) {
    const nbt::Tag *facing = arm.states.get("facing_direction");
    const int axis = facing && facing->i >= 4 ? 0 : facing && facing->i >= 2 ? 2 : 1;
    for (int side : {-1, 1}) {
      std::array<int, 3> n{x, y, z};
      n[axis] += side;
      if (n[axis] < 0 || n[axis] >= s.size[axis]) continue;
      const int32_t p = layer0[s.index(n[0], n[1], n[2])];
      const auto c = cellOf(n[0], n[1], n[2]);
      if (p >= 0 && s.palette[p].name.ends_with("piston") && placed->count(packWorld(c[0], c[1], c[2]))) return true;
    }
    return false;
  };
  for (int x = 0; x < sx; ++x)
    for (int y = 0; y < sy; ++y) {
      if (!shownLayer(y)) continue;
      for (int z = 0; z < sz; ++z) {
        const size_t i = s.index(x, y, z);
        const int32_t idx = layer0[i];
        if (idx < 0 || paletteEmpty[idx]) continue;
        if (hasPlaced) {
          const auto c = cellOf(x, y, z);
          if (placed->count(packWorld(c[0], c[1], c[2]))) continue;
          if (isPistonArm(s.palette[idx].name) && pistonPlaced(x, y, z, s.palette[idx])) continue;
        }
        solid[i] = 1;
      }
    }

  // Flat edge deduplication bitset (bits 0/1/2 = +X/+Y/+Z edge from vertex) avoids hundreds of thousands of
  // hash-table allocations during mesh rebuilds; falls back to a packed uint64 set on huge sparse dimensions.
  const uint64_t vgx = static_cast<uint64_t>(sx) + 1, vgy = static_cast<uint64_t>(sy) + 1, vgz = static_cast<uint64_t>(sz) + 1;
  const bool useEdgeGrid = buildOutlines && vgx * vgy <= 8'000'000 / std::max<uint64_t>(1, vgz);
  std::vector<uint8_t> edgeGrid(useEdgeGrid ? static_cast<size_t>(vgx * vgy * vgz) : 0, 0);
  std::unordered_set<uint64_t> edgeSet;
  auto markEdge = [&](int gx, int gy, int gz, int axis) -> bool {
    if (useEdgeGrid) {
      const size_t idx = (static_cast<size_t>(gx) * vgy + gy) * vgz + gz;
      const uint8_t bit = static_cast<uint8_t>(1u << axis);
      if (edgeGrid[idx] & bit) return false;
      edgeGrid[idx] |= bit;
      return true;
    }
    const uint64_t key = (static_cast<uint64_t>(gx) << 42) | (static_cast<uint64_t>(gy) << 22) |
                         (static_cast<uint64_t>(gz) << 2) | static_cast<uint64_t>(axis);
    return edgeSet.insert(key).second;
  };

  constexpr int kSec = 16;
  const Face worldFaces[6] = {
      worldFace(Face::Up, rot, view.mirror),    worldFace(Face::Down, rot, view.mirror),
      worldFace(Face::North, rot, view.mirror), worldFace(Face::South, rot, view.mirror),
      worldFace(Face::West, rot, view.mirror),  worldFace(Face::East, rot, view.mirror),
  };

  for (int bx = 0; bx < sx; bx += kSec)
    for (int by = 0; by < sy; by += kSec)
      for (int bz = 0; bz < sz; bz += kSec) {
        const int ex = std::min(bx + kSec, sx), ey = std::min(by + kSec, sy), ez = std::min(bz + kSec, sz);
        const uint32_t qStart = static_cast<uint32_t>(mesh.quads.size());
        const uint32_t lStart = static_cast<uint32_t>(mesh.blockLines.size());
        bool hitLimit = false;
        for (int x = bx; x < ex && !hitLimit; ++x)
          for (int y = by; y < ey && !hitLimit; ++y)
            for (int z = bz; z < ez; ++z) {
              const size_t i = s.index(x, y, z);
              if (!solid[i]) continue;
              const int32_t pal = layer0[i];
              const auto &c = colors[pal];
              const Shape &shape = shapes[pal];
              auto vertex = [&](int a, int b, int d) {
                return toWorld(x + (a ? shape.hi.x : shape.lo.x) / 16,
                               y + (b ? shape.hi.y : shape.lo.y) / 16,
                               z + (d ? shape.hi.z : shape.lo.z) / 16);
              };
              const auto first = static_cast<uint32_t>(mesh.quads.size());
              bool exposed = false;
              const std::array<int, 3> cell = cellOf(x, y, z);
              for (int f = 0; f < (shape.flat() ? 1 : 6); ++f) {
                const int nx = x + kDir[f][0], ny = y + kDir[f][1], nz = z + kDir[f][2];
                const bool inside = nx >= 0 && ny >= 0 && nz >= 0 && nx < sx && ny < sy && nz < sz;
                // A face inside the cell (the middle of a slab) is never hidden by the neighbour.
                const bool atEdge = f == 0 ? shape.hi.y == 16 : f == 1 ? shape.lo.y == 0 : true;
                if (shape.cube && atEdge && inside && solid[s.index(nx, ny, nz)]) {
                  const int32_t other = layer0[s.index(nx, ny, nz)];
                  if (covers[other] == Cover::Opaque || (covers[other] == Cover::SameOnly && other == pal)) continue;
                }
                if (mesh.quads.size() >= maxQuads) {
                  hitLimit = true;
                  break;
                }
                Quad q{};
                for (int k = 0; k < 4; ++k) {
                  // Mirroring flips the winding; reverse the corners so faces still point outward.
                  const int c4 = view.mirror ? 3 - k : k;
                  q.v[k] = vertex(kCorner[f][c4][0], kCorner[f][c4][1], kCorner[f][c4][2]);
                }
                q.r = c[0], q.g = c[1], q.b = c[2];
                if (shape.dust) q.opacity = 0.35f;
                mesh.quads.push_back(q);
                if (textures) {
                  const Face wf = worldFaces[f];
                  const FaceTexture *ft = faceTexture(pal, wf);
                  QuadUv uv{};
                  uv.tint = shape.dust;
                  uv.shade = kShade[static_cast<int>(wf)];
                  for (int k = 0; k < 4; ++k) {
                    if (!ft) {
                      uv.uv[k][0] = -1.0f;
                      continue;
                    }
                    float a, b;
                    // Map the whole tile to the model, even when both edges lie in the same half-cell.
                    const auto &v = kCorner[f][view.mirror ? 3 - k : k];
                    faceCoords(wf, 0.5f + ux * (v[0] - 0.5f) + vx * (v[2] - 0.5f), v[1],
                               0.5f + uz * (v[0] - 0.5f) + vz * (v[2] - 0.5f), a, b);
                    ft->uv(a, b, uv.uv[k][0], uv.uv[k][1]);
                  }
                  mesh.uvs.push_back(uv);
                }
                exposed = true;
              }
              if (exposed && buildOutlines && mesh.blockLines.size() < maxQuads * 3) {
                // The 12 unit edges of the block in canonical structure-local (vertex, axis) form.
                static constexpr int kCanon[12][4] = {
                    {0, 0, 0, 0}, {0, 0, 1, 0}, {0, 1, 0, 0}, {0, 1, 1, 0},  // +X
                    {0, 0, 0, 1}, {1, 0, 0, 1}, {0, 0, 1, 1}, {1, 0, 1, 1},  // +Y
                    {0, 0, 0, 2}, {1, 0, 0, 2}, {0, 1, 0, 2}, {1, 1, 0, 2},  // +Z
                };
                for (const auto &e : kCanon) {
                  const int gx = x + e[0], gy = y + e[1], gz = z + e[2], ax = e[3];
                  if (!shape.full()) {
                    if (shape.flat() && (ax == 1 || e[1])) continue;
                    mesh.blockLines.push_back({vertex(e[0], e[1], e[2]),
                                               vertex(e[0] + (ax == 0), e[1] + (ax == 1), e[2] + (ax == 2))});
                  } else if (markEdge(gx, gy, gz, ax)) {
                    mesh.blockLines.push_back(
                        {toWorld(gx, gy, gz), toWorld(gx + (ax == 0), gy + (ax == 1), gz + (ax == 2))});
                  }
                }
              }
              if (exposed) (shape.cube ? mesh.blocks : mesh.parts)
                  .push_back({cell[0], cell[1], cell[2], pal, first, static_cast<uint32_t>(mesh.quads.size()) - first});
              if (hitLimit) break;
            }
        const uint32_t qCount = static_cast<uint32_t>(mesh.quads.size()) - qStart;
        const uint32_t lCount = static_cast<uint32_t>(mesh.blockLines.size()) - lStart;
        if (qCount || lCount) {
          mesh.sections.push_back({toWorld(0.5f * (bx + ex), 0.5f * (by + ey), 0.5f * (bz + ez)), qStart, qCount,
                                   lStart, lCount});
        }
        if (hitLimit) {
          mesh.truncated = true;
          goto outline;
        }
      }

outline:
  lastQuads = mesh.quads.size();
  if (buildOutlines) lastLines = mesh.blockLines.size();
  const auto size = viewSize(s, view);
  const float x0 = origin[0], y0 = origin[1], z0 = origin[2];
  const float x1 = x0 + size[0], y1 = y0 + size[1], z1 = z0 + size[2];
  const Vec3f p[8] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
                      {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}};
  constexpr int kEdge[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                                {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  for (const auto &e : kEdge) mesh.lines.push_back({p[e[0]], p[e[1]]});
  // Outline the shown layer too, so it's easy to find while building.
  if (view.layers != View::Layers::All) {
    const float ly0 = y0 + view.layer, ly1 = ly0 + 1;
    const Vec3f q[8] = {{x0, ly0, z0}, {x1, ly0, z0}, {x1, ly0, z1}, {x0, ly0, z1},
                        {x0, ly1, z0}, {x1, ly1, z0}, {x1, ly1, z1}, {x0, ly1, z1}};
    for (const auto &e : kEdge) mesh.lines.push_back({q[e[0]], q[e[1]]});
  }
  return mesh;
}

void selectVisibleSections(const std::vector<MeshSection> &sections, const Vec3f &cam, float quadRadius, float lineRadius,
                           size_t maxQuads, size_t maxLines, std::vector<uint32_t> &quadSections,
                           std::vector<uint32_t> &lineSections, const NativeCoverage *native) {
  quadSections.clear();
  lineSections.clear();
  if (sections.empty()) return;
  constexpr float kHalfDiag = 14.0f;  // ~8 * sqrt(3) for a 16^3 section
  const float qMax2 = (quadRadius + kHalfDiag) * (quadRadius + kHalfDiag);
  const float lMax2 = (lineRadius + kHalfDiag) * (lineRadius + kHalfDiag);
  const float anyMax2 = std::max(qMax2, lMax2);
  std::vector<std::pair<float, uint32_t>> cand;
  cand.reserve(sections.size());
  for (uint32_t i = 0; i < sections.size(); ++i) {
    const auto &sec = sections[i];
    const float dx = sec.center.x - cam.x, dy = sec.center.y - cam.y, dz = sec.center.z - cam.z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 <= anyMax2) cand.emplace_back(d2, i);
  }
  std::sort(cand.begin(), cand.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
  size_t qUsed = 0, lUsed = 0;
  for (const auto &[d2, idx] : cand) {
    const auto &sec = sections[idx];
    const auto count = native ? native->missing(sec) : sec.quadCount;
    if (count && d2 <= qMax2 && qUsed < maxQuads) {
      quadSections.push_back(idx);
      qUsed += count;
    }
    if (sec.lineCount && d2 <= lMax2 && lUsed < maxLines) {
      lineSections.push_back(idx);
      lUsed += sec.lineCount;
    }
    if (qUsed >= maxQuads && lUsed >= maxLines) break;
  }
}

int32_t expectedAt(const Structure &s, std::array<int, 3> origin, const View &view, std::array<int, 3> world, bool *wantsAir) {
  if (wantsAir) *wantsAir = false;
  const auto size = viewSize(s, view);
  int cx = world[0] - origin[0], y = world[1] - origin[1], cz = world[2] - origin[2];
  if (cx < 0 || y < 0 || cz < 0 || cx >= size[0] || y >= size[1] || cz >= size[2]) return -1;
  // Undo the clockwise quarter turns one at a time (inverse of buildMesh's toWorld, per block).
  int w = size[0], d = size[2];
  const int rot = ((view.rotation % 4) + 4) % 4;
  for (int r = 0; r < rot; ++r) {
    const int px = cz, pz = w - 1 - cx;
    cx = px, cz = pz;
    std::swap(w, d);
  }
  if (view.mirror) cx = s.size[0] - 1 - cx;
  switch (view.layers) {
  case View::Layers::Single: if (y != view.layer) return -1; break;
  case View::Layers::UpTo: if (y > view.layer) return -1; break;
  default: break;
  }
  const int32_t idx = s.layers[0][s.index(cx, y, cz)];
  if (wantsAir) *wantsAir = idx >= 0 && s.palette[idx].name == "minecraft:air";
  return idx >= 0 && !isEmpty(s.palette[idx].name) && !isPistonArm(s.palette[idx].name) ? idx : -1;
}

}  // namespace bematica
