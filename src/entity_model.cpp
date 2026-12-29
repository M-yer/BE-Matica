#include "entity_model.hpp"
#include "orient.hpp"

#include <cmath>
#include <numbers>

namespace bematica {
namespace {

using Coordinates = std::array<float, 3>;
using Faces = std::vector<ModelFace>;
struct Rect {
  float x, y, w, h;
};

void rotate(float &x, float &y, float degrees) {
  const float angle = std::remainder(degrees, 360.f) * std::numbers::pi_v<float> / 180.f;
  const float c = std::cos(angle), s = std::sin(angle), a = x;
  x = c * a - s * y, y = s * a + c * y;
}
void yaw(Vec3f &v, float degrees) {
  v.x -= 8, v.z -= 8;
  rotate(v.x, v.z, degrees);
  v.x += 8, v.z += 8;
}
int horizontal(int facing) {
  constexpr int turns[] = {0, 0, 0, 2, 3, 1};
  return facing >= 0 && facing < 6 ? turns[facing] : 0;
}
int bounded(const nbt::Tag &tag, const char *key, int fallback, int hi) {
  const double n = number(tag, key).value_or(fallback);
  return n >= 0 && n <= hi ? static_cast<int>(n) : fallback;
}
int direction(const BlockState &b) {
  if (const auto *d = b.states.get("minecraft:cardinal_direction")) {
    const int dir = orient::detail::dirFromName(d->s);
    if (dir >= 0) return dir;
  }
  return horizontal(bounded(b.states, "facing_direction", 2, 5));
}

struct Skin {
  const TextureAtlas &atlas;
  Tile tile{};
  float width = 1, height = 1;
  bool select(const std::string &key, float w = 0, float h = 0, size_t variant = 0) {
    const auto it = atlas.tiles.find(key);
    if (it == atlas.tiles.end() || it->second.empty()) return false;
    tile = it->second[variant < it->second.size() ? variant : 0];
    width = w ? w : tile.w, height = h ? h : tile.h;
    return tile.w && tile.h;
  }
  void uv(float x, float y, float (&out)[2]) const {
    out[0] = (tile.x + x * tile.w / width) / atlas.width;
    out[1] = (tile.y + y * tile.h / height) / atlas.height;
  }
};

// Box UV nets in the pack unfold into a top/bottom pair above four side panels.
// Clipping a double-width / double-length model interpolates the original face UV.
struct BoxClip {
  int axis = 0;
  float lo = -10000, hi = 10000;
};
void box(Faces &out, const Skin &skin, const GeometryCube &box, BoxClip clip = {}, bool wrap = true) {
  const auto [x, y, z] = box.size;
  const auto [u, v] = box.uv;
  const Rect panels[] = {{u + z, v, x, z}, {u + z + x, v, x, z},    {u + z, v + z, x, y}, {u + 2 * z + x, v + z, x, y},
                         {u, v + z, z, y}, {u + z + x, v + z, z, y}};
  auto lo = box.origin, hi = lo;
  for (int i = 0; i < 3; ++i) {
    hi[i] += box.size[i] + box.inflate;
    lo[i] -= box.inflate;
  }
  auto min = lo, max = hi;
  min[clip.axis] = std::max(lo[clip.axis], clip.lo), max[clip.axis] = std::min(hi[clip.axis], clip.hi);
  if (min[clip.axis] >= max[clip.axis]) return;
  for (int f = 0; f < 6; ++f) {
    constexpr int axes[] = {1, 1, 2, 2, 0, 0};
    constexpr bool high[] = {true, false, false, true, false, true};
    if (axes[f] == clip.axis && (high[f] ? max[clip.axis] < hi[clip.axis] : min[clip.axis] > lo[clip.axis])) continue;
    const Rect r = wrap ? panels[f] : Rect{0, 0, skin.width, skin.height};
    ModelFace face;
    // Each face is ordered top left, bottom left, bottom right, top right as seen from outside.
    for (int k = 0; k < 4; ++k) {
      const float a = k >= 2, b = k == 0 || k == 3;
      const float points[][3] = {{a, 1, 1 - b}, {a, 0, b}, {1 - a, b, 0}, {a, b, 1}, {0, b, a}, {1, b, 1 - a}};
      Coordinates p{}, frac{};
      for (int d = 0; d < 3; ++d) {
        p[d] = points[f][d] ? max[d] : min[d];
        frac[d] = hi[d] > lo[d] ? (p[d] - lo[d]) / (hi[d] - lo[d]) : 0;
      }
      float tu, tv;
      faceCoords(static_cast<Face>(f), frac[0], frac[1], frac[2], tu, tv);
      if (box.mirror) tu = 1 - tu;
      skin.uv(r.x + tu * r.w, r.y + (1 - tv) * r.h, face.texture.uv[k]);
      for (int d = 0; d < 3; ++d)
        p[d] -= box.pivot[d];
      if (box.rotation[2]) rotate(p[0], p[1], box.rotation[2]);
      for (int d = 0; d < 3; ++d)
        p[d] += box.pivot[d];
      face.quad.v[k] = {p[0], p[1], p[2]};
    }
    face.quad.r = face.quad.g = face.quad.b = face.texture.shade = 1;
    out.push_back(face);
  }
}

GeometryCube cube(Coordinates pos, Coordinates size, float u = 0, float v = 0) {
  GeometryCube c;
  c.origin = pos, c.size = size, c.uv = {u, v};
  return c;
}

void mountNorth(Vec3f &v, int facing) {
  if (facing < 2) {
    v.y -= 8, v.z -= 8;
    rotate(v.y, v.z, facing == 1 ? 90 : -90);
    v.y += 8, v.z += 8;
  } else
    yaw(v, horizontal(facing) * 90);
}

const std::string entity = "textures/entity/";

Faces chestModel(const BlockState &block, const std::string &name, const nbt::Tag &actor, std::array<int64_t, 3> pos, Skin skin) {
  Faces faces;
  const int dir = direction(block);
  const double dx = number(actor, "pairx").value_or(pos[0]) - number(actor, "x").value_or(pos[0]);
  const double dz = number(actor, "pairz").value_or(pos[2]) - number(actor, "z").value_or(pos[2]);
  const bool paired = actor.get("pairx") && actor.get("pairz") && name != "ender_chest" && std::abs(dx) + std::abs(dz) == 1 &&
                      ((dir % 2 == 0 && dx != 0) || (dir % 2 && dz != 0));
  const bool first = (dir == 0 ? dx : dir == 1 ? dz : dir == 2 ? -dx : -dz) > 0;
  std::string tex = "normal";
  if (name == "ender_chest")
    tex = "ender";
  else if (name == "trapped_chest")
    tex = "trapped";
  else if (name.ends_with("copper_chest")) {
    tex = "copper_default";
    for (const char *stage : {"weathered", "exposed", "oxidized"})
      if (name.find(stage) != name.npos) tex = "copper_" + std::string(stage);
  }
  if (paired) tex = tex == "normal" ? "double_normal" : tex + "_double";
  if (!skin.select(entity + "chest/" + tex, paired ? 128 : 64, 64)) return {};
  const float width = paired ? 30 : 14;
  const BoxClip half{0, paired && !first ? 16.f : 0.f, paired && !first ? 32.f : 16.f};
  box(faces, skin, cube({1, 0, 1}, {width, 10, 14}, 0, 19), half);
  box(faces, skin, cube({1, 9, 1}, {width, 5, 14}), half);
  box(faces, skin, cube({width / 2, 7, 0}, {2, 4, 1}), half);
  if (paired && !first)
    for (auto &f : faces)
      for (auto &v : f.quad.v)
        v.x -= 16;
  for (auto &f : faces)
    for (auto &v : f.quad.v)
      yaw(v, dir * 90);
  return faces;
}

Faces signModel(const BlockState &block, const std::string &name, Skin skin) {
  Faces faces;
  const auto &states = block.states;
  float turn = direction(block) * 90;
  const bool hanging = name.ends_with("hanging_sign");
  const bool wall = name.find("wall") != name.npos || (hanging && !bounded(states, "hanging", 1, 1));
  auto wood = name.substr(0, name.find(hanging ? "hanging_sign" : wall ? "wall_sign" : "standing_sign"));
  if (wood.ends_with('_')) wood.pop_back();
  if (wood.empty() || wood == "sign") wood = "oak";
  if (wood == "darkoak") wood = "dark_oak";
  if (hanging) {
    if (!skin.select(entity + wood + "_hanging_sign", 64, 32)) return {};
    box(faces, skin, cube({1, 0, 7}, {14, 10, 2}, 0, 12));
    if (wall) box(faces, skin, cube({0, 14, 6}, {16, 2, 4}));
    // The pack stores the chain links as cutout sprites.
    auto chain = [&](float x, float w, float u, float uw) {
      ModelFace f;
      f.quad.v[0] = {x + w, 16, 8};
      f.quad.v[1] = {x + w, 10, 8};
      f.quad.v[2] = {x, 10, 8};
      f.quad.v[3] = {x, 16, 8};
      for (int k = 0; k < 4; ++k)
        skin.uv(u + (k >= 2 ? uw : 0), 6 + (k == 1 || k == 2 ? 6 : 0), f.texture.uv[k]);
      f.texture.shade = f.quad.r = f.quad.g = f.quad.b = 1;
      faces.push_back(f);
      std::reverse(std::begin(f.quad.v), std::end(f.quad.v));
      for (int k = 0; k < 2; ++k)
        std::swap(f.texture.uv[k], f.texture.uv[3 - k]);
      faces.push_back(f);
    };
    if (!wall && bounded(states, "attached_bit", 0, 1))
      chain(2, 12, 14, 12);
    else {
      chain(2, 3, 0, 3);
      chain(11, 3, 6, 3);
    }
  } else {
    if (!skin.select(entity + wood + "_sign", 64, 32) &&
        !skin.select(entity + "sign_" + (wood == "dark_oak" ? "darkoak" : wood), 64, 32) && !skin.select(entity + "sign", 64, 32))
      return {};
    box(faces, skin, cube({-12, wall ? -6.f : 0.f, -1}, {24, 12, 2}));
    if (!wall) box(faces, skin, cube({-1, -14, -1}, {2, 14, 2}, 0, 14));
    for (auto &f : faces)
      for (auto &v : f.quad.v) {
        v.x = 8 + v.x * 2 / 3;
        v.y = (wall ? 8.f : 9.333333f) + v.y * 2 / 3;
        v.z = (wall ? 15.333333f : 8.f) + v.z * 2 / 3;
      }
  }
  if (!wall) turn = 180 + 22.5f * bounded(states, "ground_sign_direction", 0, 15);
  for (auto &f : faces)
    for (auto &v : f.quad.v)
      yaw(v, turn);
  return faces;
}

Faces frameModel(const std::string &name, const nbt::Tag &actor, int facing, Skin skin, const TextureResolver &resolver) {
  Faces faces;
  if (!skin.select(name == "glow_frame" ? "textures/blocks/glow_item_frame" : "textures/blocks/itemframe_background")) return {};
  box(faces, skin, cube({2, 2, 15}, {12, 12, 1}), {}, false);
  const auto *item = actor.get("Item", nbt::Type::Compound);
  const nbt::Tag *id = item ? item->get("Name", nbt::Type::String) : nullptr;
  if (item && !id) id = item->get("id", nbt::Type::String);
  if (id) {
    const auto first = faces.size();
    auto key = id->s;
    if (key.starts_with("minecraft:")) key.erase(0, 10);
    // The vanilla icon manifest groups tools by material and uses these older filenames.
    if (key.starts_with("wooden_")) key.replace(0, 7, "wood_");
    if (key.starts_with("golden_") && !skin.atlas.tiles.contains("item/" + key)) key.replace(0, 7, "gold_");
    if (!item->get("Block", nbt::Type::Compound) && skin.select("item/" + key, 0, 0, bounded(*item, "Damage", 0, 65535))) {
      box(faces, skin, cube({3, 3, 14.75f}, {10, 10, 0.1f}), {}, false);
      // One front-facing sprite, with the alpha margins intact.
      faces[first] = faces[first + 2];
      faces.resize(first + 1);
    } else {
      BlockState held{id->s, nbt::makeCompound()};
      if (const auto *b = item->get("Block", nbt::Type::Compound)) {
        if (const auto *n = b->get("name", nbt::Type::String)) held.name = n->s;
        if (const auto *s = b->get("states", nbt::Type::Compound)) held.states = *s;
      }
      box(faces, skin, cube({5, 5, 9}, {6, 6, 6}), {}, false);
      for (int f = 0; f < 6; ++f) {
        FaceTexture t;
        if (!resolver.resolve(held, static_cast<Face>(f), 0, false, t)) {
          faces.resize(first);
          break;
        }
        for (int k = 0; k < 4; ++k)
          t.uv(k >= 2, k == 0 || k == 3, faces[first + f].texture.uv[k][0], faces[first + f].texture.uv[k][1]);
      }
    }
    const auto *rotation = actor.get("ItemRotation");
    float degrees = std::remainder(number(actor, "ItemRotation").value_or(0), 360.);
    if (rotation && rotation->type == nbt::Type::Byte) degrees *= 45;
    for (size_t i = first; i < faces.size(); ++i)
      for (auto &v : faces[i].quad.v) {
        v.x -= 8, v.y -= 8;
        rotate(v.x, v.y, degrees);
        v.x += 8, v.y += 8;
      }
  }
  for (auto &f : faces)
    for (auto &v : f.quad.v)
      mountNorth(v, facing);
  return faces;
}

Faces geometryModel(const std::string &name, const nbt::Tag &states, const nbt::Tag &actor, EntityKind kind, int facing, Skin skin) {
  Faces faces;
  const auto &atlas = skin.atlas;
  float turn = 0;
  std::string model, tex;
  BoxClip clip;
  float w = 64, h = 64;
  const bool headHalf = bounded(states, "head_piece_bit", 0, 1);
  const bool bed = kind == EntityKind::Bed, shulker = kind == EntityKind::Shulker;
  int shulkerFacing = 1;
  if (bed) {
    int color = bounded(actor, "color", 14, 15);
    if (!actor.get("color"))
      for (int i = 0; i < 16; ++i)
        if (name == std::string(i == 8 ? "light_gray" : dyeNames[i]) + "_bed") color = i;
    model = "bed";
    tex = "bed/" + std::string(dyeNames[color]);
    clip = {1, headHalf ? 16.f : 0.f, headHalf ? 32.f : 16.f};
    turn = 180 + 90 * bounded(states, "direction", 0, 3);
  } else if (shulker) {
    model = "shulker";
    auto color = name.substr(0, name.find("shulker_box"));
    if (color.ends_with('_')) color.pop_back();
    if (color == "light_gray") color = "silver";
    tex = "shulker/shulker_" + (color.empty() ? "undyed" : color);
    shulkerFacing = bounded(actor, "facing", facing, 5);
    turn = 0;
  } else if (kind == EntityKind::Head) {
    const char *types[] = {"skeleton", "wither_skeleton", "zombie", "player", "creeper", "dragon", "piglin"};
    int type = bounded(actor, "SkullType", 0, 6);
    for (int i = 0; i < 7; ++i)
      if (name.starts_with(std::string(types[i]) + "_")) type = i;
    model = type == 5 ? "dragon_head" : type == 6 ? "piglin" : type == 3 ? "player_head" : "mob_head";
    tex = type == 5 ? "dragon/dragon" : type == 6 ? "piglin/piglin" : type == 3 ? "steve" : "skulls/" + std::string(types[type]);
    if (type == 5)
      w = h = 256;
    else if (model == "mob_head")
      h = 32;
    turn = facing < 2 ? 180 + std::remainder(number(actor, "Rotation").value_or(22.5 * bounded(actor, "Rot", 0, 15)), 360.)
                      : horizontal(facing) * 90;
  } else
    return {};
  const auto it = atlas.geometry.find("geometry." + model);
  if (it == atlas.geometry.end() || !skin.select(entity + tex, w, h)) return {};
  for (const auto &c : it->second)
    box(faces, skin, c, clip);
  for (auto &f : faces)
    for (auto &v : f.quad.v) {
      if (bed)
        v = {16 - v.x, 9 - v.z, (headHalf ? 32.f : 16.f) - v.y};
      else if (shulker) {
        v.x += 8;
        v.z += 8;
        if (shulkerFacing != 1) {
          v.y -= 8;
          v.z -= 8;
          rotate(v.y, v.z, shulkerFacing == 0 ? 180 : -90);
          v.y += 8;
          v.z += 8;
          if (shulkerFacing >= 2) yaw(v, horizontal(shulkerFacing) * 90);
        }
      } else {
        const float scale = model == "dragon_head" ? 0.5f : 1.f;
        v = {8 + v.x * scale, (v.y - (model == "dragon_head" ? 16.f : 24.f)) * scale + (facing >= 2 ? 4 : 0),
             (facing >= 2 ? 12.f : 8.f) + v.z * scale};
      }
    }
  if (turn)
    for (auto &f : faces)
      for (auto &v : f.quad.v)
        yaw(v, turn);
  return faces;
}
} // namespace

std::vector<ModelFace> entityModel(const BlockState &block, const nbt::Tag &actor, EntityKind kind, std::array<int64_t, 3> pos,
                                   const TextureResolver &resolver) {
  const std::string name = block.name.substr(block.name.find(':') + 1);
  Skin skin{resolver.atlas()};
  const int facing = bounded(block.states, "facing_direction", 1, 5);
  switch (kind) {
  case EntityKind::Chest:
    return chestModel(block, name, actor, pos, skin);
  case EntityKind::Sign:
    return signModel(block, name, skin);
  case EntityKind::Frame:
    return frameModel(name, actor, facing, skin, resolver);
  case EntityKind::Bed:
  case EntityKind::Shulker:
  case EntityKind::Head:
    return geometryModel(name, block.states, actor, kind, facing, skin);
  default:
    return {};
  }
}
} // namespace bematica
