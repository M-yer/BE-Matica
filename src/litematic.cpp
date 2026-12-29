#include "litematic.hpp"

#include "blockmap.hpp"
#include "block_entity.hpp"

#include <charconv>
#include "gzip.hpp"

#include <algorithm>
#include <bit>
#include <climits>
#include <map>
#include <new>

namespace bematica {
namespace {

bool fail(std::string &error, std::string msg) {
  error = std::move(msg);
  return false;
}

bool readXyz(const nbt::Tag *tag, std::array<int32_t, 3> &out) {
  if (!tag) return false;
  static constexpr const char *kAxes[] = {"x", "y", "z"};
  for (int k = 0; k < 3; ++k) {
    const auto *v = tag->get(kAxes[k], nbt::Type::Int);
    if (!v) return false;
    out[k] = static_cast<int32_t>(v->i);
  }
  return true;
}

struct Region {
  const nbt::Tag *tag;
  std::array<int32_t, 3> min, size;  // size is positive; min is the lowest corner
};

bool isEmpty(const std::string &name) {
  return name == "minecraft:air" || name == "minecraft:cave_air" || name == "minecraft:void_air" ||
         name == "minecraft:structure_void";
}

// Some Bedrock tools write Bedrock names and states into a .litematic. Such a file has data version 0, or a block whose
// properties are all Bedrock states of that block and not Java ones.
bool hasBedrockBlocks(const nbt::Tag &root, const std::vector<Region> &list, const BlockMap &map) {
  if (const auto *v = root.get("MinecraftDataVersion", nbt::Type::Int); v && v->i == 0) return true;
  std::map<std::string, const BlockState *> bedrock;
  for (const BlockState &b : BlockMap::bedrockBlocks()) bedrock.emplace(b.name, &b);
  for (const auto &r : list)
    if (const auto *palette = r.tag->get("BlockStatePalette", nbt::Type::List))
      for (const auto &entry : palette->items) {
        const auto *name = entry.get("Name", nbt::Type::String);
        const auto *props = entry.get("Properties", nbt::Type::Compound);
        if (!name || !props || props->keys.empty()) continue;
        const auto it = bedrock.find(name->s);
        if (it != bedrock.end() && std::all_of(props->keys.begin(), props->keys.end(), [&](const std::string &key) {
              return it->second->states.get(key) && !map.hasJavaProp(name->s, key);
            }))
          return true;
      }
  return false;
}

// A Bedrock palette entry: properties are strings here, so give them back the type the block's state has.
BlockState bedrockEntry(const std::string &name, const nbt::Tag *props, int32_t version) {
  const auto &known = BlockMap::bedrockBlocks();
  const auto it = std::find_if(known.begin(), known.end(), [&](const BlockState &b) { return b.name == name; });
  BlockState out{name, nbt::makeCompound(), version};
  for (size_t k = 0; props && k < props->keys.size(); ++k) {
    const std::string &key = props->keys[k], &v = props->items[k].s;
    const auto *like = it != known.end() ? it->states.get(key) : nullptr;
    const bool truth = v == "true" || v == "false";
    const bool number = !v.empty() && v.size() < 10 && std::all_of(v.begin(), v.end(), [](char c) { return c >= '0' && c <= '9'; });
    if (like ? like->type == nbt::Type::String : !truth && !number) {
      nbt::put(out.states, key, nbt::makeString(v));
    } else {
      const bool byte = like ? like->type == nbt::Type::Byte : truth || key.ends_with("_bit");
      nbt::put(out.states, key, nbt::makeInt(byte ? nbt::Type::Byte : nbt::Type::Int, truth ? v == "true" : number ? std::stoi(v) : 0));
    }
  }
  return out;
}

// Bedrock actor positions and chest links must use the same coordinate space.
void setActorField(nbt::Tag &actor, std::string key, nbt::Tag value) {
  for (size_t k = 0; k < actor.keys.size(); ++k) {
    if (actor.keys[k] == key) {
      actor.items[k] = std::move(value);
      return;
    }
  }
  nbt::put(actor, std::move(key), std::move(value));
}

void locateJavaActor(nbt::Tag &actor, EntityKind kind, std::string_view block, const std::array<int, 3> &pos) {
  const char *id = nullptr;
  switch (kind) {
  case EntityKind::Chest:
    id = block.ends_with("ender_chest") ? "EnderChest" : "Chest";
    break;
  case EntityKind::Shulker:
    id = "ShulkerBox";
    break;
  case EntityKind::Bed:
    id = "Bed";
    break;
  case EntityKind::Head:
    id = "Skull";
    break;
  case EntityKind::Sign:
    id = block.ends_with("hanging_sign") ? "HangingSign" : "Sign";
    break;
  case EntityKind::Frame:
    id = block.ends_with("glow_frame") ? "GlowItemFrame" : "ItemFrame";
    break;
  default:
    return;
  }
  setActorField(actor, "id", nbt::makeString(id));
  const char *axes[] = {"x", "y", "z"};
  for (int d = 0; d < 3; ++d)
    setActorField(actor, axes[d], nbt::makeInt(nbt::Type::Int, pos[d]));
}

// Java keeps some Bedrock block-entity attributes in the palette. Convert them before
// palette deduplication (two differently coloured beds map to the same Bedrock block).
nbt::Tag javaAppearance(const std::string &name, const BlockMap::Props &props, EntityKind kind) {
  using namespace nbt;
  Tag actor = makeCompound();
  auto value = [&](const char *key) -> std::string_view {
    for (const auto &[k, v] : props) if (k == key) return v;
    return {};
  };
  if (kind == EntityKind::Bed) {
    for (int c = 0; c < 16; ++c) {
      const std::string dye = c == 8 ? "light_gray" : dyeNames[c];
      if (name.ends_with(":" + dye + "_bed")) put(actor, "color", makeInt(Type::Byte, c));
    }
  } else if (kind == EntityKind::Shulker) {
    const char *dirs[] = {"down", "up", "north", "south", "west", "east"};
    for (int d = 0; d < 6; ++d)
      if (value("facing") == dirs[d]) put(actor, "facing", makeInt(Type::Byte, d));
  } else if (kind == EntityKind::Head && !value("rotation").empty()) {
    int step = 0;
    const auto str = value("rotation");
    if (std::from_chars(str.data(), str.data() + str.size(), step).ec == std::errc{} && step >= 0 && step < 16) {
      Tag yaw;
      yaw.type = Type::Float, yaw.f = step * 22.5;
      put(actor, "Rotation", std::move(yaw));
    }
  } else if (kind == EntityKind::Chest && (value("type") == "left" || value("type") == "right")) {
    const int side = value("type") == "left" ? 1 : -1;
    const auto dir = value("facing");
    put(actor, "pairx", makeInt(Type::Int, (dir == "north" ? 1 : dir == "south" ? -1 : 0) * side));
    put(actor, "pairz", makeInt(Type::Int, (dir == "east" ? 1 : dir == "west" ? -1 : 0) * side));
  }
  return actor;
}

}  // namespace

bool loadLitematic(std::span<const uint8_t> data, Structure &out, LitematicInfo &info, std::string &error,
                   size_t maxMemoryBytes) {
  try {
    std::vector<uint8_t> raw;
    const size_t gunzipLimit = maxMemoryBytes ? std::min<size_t>(1536u << 20, maxMemoryBytes) : (1536u << 20);
    if (!gunzip(data, raw, gunzipLimit, error)) {
      if (maxMemoryBytes && error == "file too large once unpacked")
        error = "not enough free memory to unpack this schematic";
      return false;
    }
    nbt::Tag root;
    if (!nbt::parse(raw, root, error, nbt::Endian::Big)) return false;
    std::vector<uint8_t>().swap(raw);  // the parsed tree holds everything now

    out = Structure{};
    info = LitematicInfo{};
    if (const auto *meta = root.get("Metadata", nbt::Type::Compound)) {
      if (const auto *n = meta->get("Name", nbt::Type::String)) info.name = n->s;
      if (const auto *a = meta->get("Author", nbt::Type::String)) info.author = a->s;
    }
    const auto *regions = root.get("Regions", nbt::Type::Compound);
    if (!regions || regions->items.empty()) return fail(error, "no regions in file");

    // A region's Size can be negative: it then extends from Position towards smaller coordinates.
    std::vector<Region> list;
    std::array<int64_t, 3> lo{INT64_MAX, INT64_MAX, INT64_MAX}, hi{INT64_MIN, INT64_MIN, INT64_MIN};
    for (const auto &tag : regions->items) {
      Region r{&tag, {}, {}};
      std::array<int32_t, 3> pos, size;
      if (!readXyz(tag.get("Position", nbt::Type::Compound), pos) || !readXyz(tag.get("Size", nbt::Type::Compound), size))
        return fail(error, "region without position or size");
      for (int k = 0; k < 3; ++k) {
        if (size[k] == 0 || size[k] == INT_MIN) return fail(error, "empty region");
        r.size[k] = std::abs(size[k]);
        const int64_t rmin = size[k] > 0 ? int64_t(pos[k]) : int64_t(pos[k]) + size[k] + 1;
        if (rmin < INT_MIN || rmin > INT_MAX) return fail(error, "schematic too large");
        r.min[k] = static_cast<int32_t>(rmin);
        lo[k] = std::min(lo[k], rmin);
        hi[k] = std::max(hi[k], rmin + r.size[k]);
      }
      list.push_back(r);
    }
    info.regions = static_cast<int>(list.size());
    for (int k = 0; k < 3; ++k) {
      const int64_t span = hi[k] - lo[k];
      if (span <= 0 || span > INT_MAX) return fail(error, "schematic too large");
      out.size[k] = static_cast<int32_t>(span);
    }
    constexpr uint64_t kMaxVolume = 1u << 26;  // same cap as .mcstructure loading
    if (static_cast<uint64_t>(out.size[0]) * out.size[1] > kMaxVolume / out.size[2]) return fail(error, "schematic too large");
    const uint64_t needBytes = static_cast<uint64_t>(out.volume()) * 2 * sizeof(int32_t);
    if (maxMemoryBytes && needBytes > maxMemoryBytes)
      return fail(error, "not enough free memory for this schematic (" +
                             std::to_string(std::max<uint64_t>(1, needBytes >> 20)) + " MB)");
    out.layers[0].assign(out.volume(), -1);
    out.layers[1].assign(out.volume(), -1);

    std::vector<std::string> javaNames;
    for (const auto &r : list)
      if (const auto *palette = r.tag->get("BlockStatePalette", nbt::Type::List))
        for (const auto &entry : palette->items)
          if (const auto *name = entry.get("Name", nbt::Type::String)) javaNames.push_back(name->s);
    const BlockMap map = BlockMap::forBlocks(javaNames);
    if (!map.version()) return fail(error, "block table missing");
    const bool bedrockFile = hasBedrockBlocks(root, list, map);
    std::map<std::string, int32_t> paletteIndex;  // Bedrock state text -> index in out.palette
    auto addBedrock = [&](const BlockState &bs) {
      std::string key = bs.name;
      for (size_t k = 0; k < bs.states.keys.size(); ++k)
        key += "|" + bs.states.keys[k] + "=" + std::to_string(bs.states.items[k].i) + bs.states.items[k].s;
      auto [it, added] = paletteIndex.emplace(key, static_cast<int32_t>(out.palette.size()));
      if (added) out.palette.push_back(bs);
      return it->second;
    };
    BlockState water{"minecraft:water", nbt::makeCompound(), map.version()};
    nbt::put(water.states, "liquid_depth", nbt::makeInt(nbt::Type::Int, 0));

    for (const auto &r : list) {
      const auto *palette = r.tag->get("BlockStatePalette", nbt::Type::List);
      const auto *states = r.tag->get("BlockStates", nbt::Type::LongArray);
      if (!palette || palette->items.empty() || !states) return fail(error, "region without blocks");

      // Each Java palette entry becomes a Bedrock palette index (-1 = nothing) and maybe water.
      std::vector<int32_t> toLayer0, toLayer1;
      std::vector<nbt::Tag> appearance;
      for (const auto &entry : palette->items) {
        const auto *name = entry.get("Name", nbt::Type::String);
        if (!name) return fail(error, "palette entry without name");
        BlockMap::Props props;
        bool waterlogged = false;
        if (const auto *p = entry.get("Properties", nbt::Type::Compound))
          for (size_t k = 0; k < p->keys.size(); ++k) {
            props.emplace_back(p->keys[k], p->items[k].s);
            if (p->keys[k] == "waterlogged" && p->items[k].s == "true") waterlogged = true;
          }
        std::sort(props.begin(), props.end());
        BlockState bs;
        if (isEmpty(name->s)) {
          toLayer0.push_back(-1);
        } else if (bedrockFile) {
          toLayer0.push_back(addBedrock(bedrockEntry(name->s, entry.get("Properties", nbt::Type::Compound), map.version())));
        } else if (map.toBedrock(name->s, props, bs)) {
          toLayer0.push_back(addBedrock(bs));
        } else {
          if (std::find(info.unknownBlocks.begin(), info.unknownBlocks.end(), name->s) == info.unknownBlocks.end())
            info.unknownBlocks.push_back(name->s);
          toLayer0.push_back(-1);
        }
        appearance.push_back(!bedrockFile && toLayer0.back() >= 0 ?
            javaAppearance(name->s, props, entityKind(out.palette[toLayer0.back()].name)) : nbt::Tag{});
        toLayer1.push_back(waterlogged ? addBedrock(water) : -1);
      }

      // Litematica packs entries tightly, letting one entry span two longs; index order is y, z, x.
      const int bits = std::max(2, std::bit_width(palette->items.size() - 1));
      const uint64_t mask = (uint64_t{1} << bits) - 1;
      const size_t count = static_cast<size_t>(r.size[0]) * r.size[1] * r.size[2];
      if (states->ints.size() * 64 < count * bits) return fail(error, "block data shorter than region");
      for (size_t idx = 0; idx < count; ++idx) {
        const size_t bit = idx * bits, word = bit >> 6, offset = bit & 63;
        uint64_t v = static_cast<uint64_t>(states->ints[word]) >> offset;
        if (offset + bits > 64) v |= static_cast<uint64_t>(states->ints[word + 1]) << (64 - offset);
        v &= mask;
        if (v >= toLayer0.size()) return fail(error, "block outside palette");
        const int x = static_cast<int>(idx % r.size[0]);
        const int z = static_cast<int>(idx / r.size[0] % r.size[2]);
        const int y = static_cast<int>(idx / (static_cast<size_t>(r.size[0]) * r.size[2]));
        const size_t at = out.index(static_cast<int>(r.min[0] - lo[0]) + x, static_cast<int>(r.min[1] - lo[1]) + y,
                                    static_cast<int>(r.min[2] - lo[2]) + z);
        if (toLayer0[v] >= 0) {
          out.layers[0][at] = toLayer0[v];
          out.blockEntities.erase(at);
          if (!appearance[v].keys.empty()) {
            auto &actor = out.blockEntities[at] = appearance[v];
            const std::array<int, 3> cell{int(r.min[0] - lo[0]) + x, int(r.min[1] - lo[1]) + y, int(r.min[2] - lo[2]) + z};
            if (const auto *pair = actor.get("pairx")) {
              setActorField(actor, "pairx", nbt::makeInt(nbt::Type::Int, cell[0] + pair->i));
              setActorField(actor, "pairz", nbt::makeInt(nbt::Type::Int, cell[2] + actor.get("pairz")->i));
            }
            const auto &name = out.palette[toLayer0[v]].name;
            locateJavaActor(actor, entityKind(name), name, cell);
          }
        }
        if (toLayer1[v] >= 0) out.layers[1][at] = toLayer1[v];
      }
      auto regionIndex = [&](const std::array<int32_t, 3> &pos) -> std::optional<size_t> {
        for (int d = 0; d < 3; ++d) if (pos[d] < 0 || pos[d] >= r.size[d]) return {};
        return out.index(r.min[0] - lo[0] + pos[0], r.min[1] - lo[1] + pos[1], r.min[2] - lo[2] + pos[2]);
      };
      if (const auto *actors = r.tag->get("TileEntities", nbt::Type::List)) {
        for (const auto &actor : actors->items) {
          std::array<int32_t, 3> pos;
          if (!readXyz(&actor, pos)) continue;
          const auto at = regionIndex(pos);
          if (!at || out.layers[0][*at] < 0 || entityKind(out.palette[out.layers[0][*at]].name) == EntityKind::None) continue;
          auto &dst = out.blockEntities[*at];
          if (bedrockFile) {
            dst = actor;
            continue;
          }
          if (dst.type != nbt::Type::Compound) dst = nbt::makeCompound();
          // Only import display attributes. Java inventories and sign components have
          // different Bedrock encodings and must not be written back as Bedrock NBT.
          for (auto key : {"color", "facing", "Rot", "Rotation", "SkullType", "ItemRotation", "Item"})
            if (const auto *field = actor.get(key); field && !dst.get(key)) nbt::put(dst, key, *field);
          const auto &name = out.palette[out.layers[0][*at]].name;
          locateJavaActor(dst, entityKind(name), name,
                          {int(r.min[0] - lo[0]) + pos[0], int(r.min[1] - lo[1]) + pos[1], int(r.min[2] - lo[2]) + pos[2]});
        }
      }
      // In a Java region a hanging frame is an entity anchored to a tile.
      if (const auto *entities = r.tag->get("Entities", nbt::Type::List)) {
        for (const auto &entity : entities->items) {
          const auto *id = entity.get("id", nbt::Type::String);
          if (!id || (id->s != "minecraft:item_frame" && id->s != "minecraft:glow_item_frame")) continue;
          std::array<int32_t, 3> pos{};
          const char *axes[] = {"TileX", "TileY", "TileZ"};
          bool anchored = true;
          for (int d = 0; d < 3; ++d) {
            const auto *axis = entity.get(axes[d], nbt::Type::Int);
            if (!axis) { anchored = false; break; }
            pos[d] = static_cast<int32_t>(axis->i);
          }
          auto at = anchored ? regionIndex(pos) : std::nullopt;
          // Some writers keep absolute TileX/Y/Z but store Pos relative to the region.
          if (!at) {
            const auto *location = entity.get("Pos", nbt::Type::List);
            if (!location || location->listType != nbt::Type::Double || location->items.size() != 3) continue;
            for (int d = 0; d < 3; ++d) {
              const double v = location->items[d].f;
              pos[d] = std::isfinite(v) && v >= 0 && v < r.size[d] ? static_cast<int32_t>(v) : -1;
            }
            at = regionIndex(pos);
          }
          if (!at || out.layers[0][*at] >= 0) continue;
          BlockState frame{id->s == "minecraft:item_frame" ? "minecraft:frame" : "minecraft:glow_frame",
                           nbt::makeCompound(), map.version()};
          const double facing = number(entity, "Facing").value_or(2);
          nbt::put(frame.states, "facing_direction", nbt::makeInt(nbt::Type::Int, facing >= 0 && facing <= 5 ? int(facing) : 2));
          out.layers[0][*at] = addBedrock(frame);
          auto &actor = out.blockEntities[*at] = nbt::makeCompound();
          locateJavaActor(actor, EntityKind::Frame, frame.name,
                          {int(r.min[0] - lo[0]) + pos[0], int(r.min[1] - lo[1]) + pos[1], int(r.min[2] - lo[2]) + pos[2]});
          if (const auto *item = entity.get("Item", nbt::Type::Compound)) {
            if (const auto *name = item->get("id", nbt::Type::String)) {
              auto stack = nbt::makeCompound();
              nbt::put(stack, "Name", *name);
              nbt::put(stack, "Count", nbt::makeInt(nbt::Type::Byte, 1));
              nbt::put(actor, "Item", std::move(stack));
            }
          }
          nbt::Tag yaw;
          yaw.type = nbt::Type::Float;
          yaw.f = 45 * std::remainder(number(entity, "ItemRotation").value_or(0), 8.);
          nbt::put(actor, "ItemRotation", std::move(yaw));
        }
      }
    }
    return true;
  } catch (const std::bad_alloc &) {
    out = Structure{};
    return fail(error, "not enough free memory for this schematic");
  }
}

}  // namespace bematica
