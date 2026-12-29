#include "verify.hpp"

#include "orient.hpp"

namespace bematica::verify {

namespace {

std::string_view stripNs(std::string_view k) {
  constexpr std::string_view kNs = "minecraft:";
  return k.substr(0, kNs.size()) == kNs ? k.substr(kNs.size()) : k;
}

const nbt::Tag *findState(const nbt::Tag &compound, std::string_view key) {
  const std::string_view bare = stripNs(key);
  const size_t n = std::min(compound.keys.size(), compound.items.size());
  for (size_t i = 0; i < n; ++i)
    if (compound.keys[i] == key || stripNs(compound.keys[i]) == bare) return &compound.items[i];
  return nullptr;
}

bool isIntTag(nbt::Type t) {
  return t == nbt::Type::Byte || t == nbt::Type::Short || t == nbt::Type::Int || t == nbt::Type::Long;
}

}  // namespace

bool isDynamicStateKey(std::string_view key) {
  const std::string_view k = stripNs(key);
  for (std::string_view dyn : {
           "open_bit",
           "in_wall_bit",
           "redstone_signal",
           "powered_bit",
           "triggered_bit",
           "button_pressed_bit",
           "output_lit_bit",
           "rail_data_bit",
           "active",
           "lit",
           "attached_bit",
           "disarmed_bit",
           "suspended_bit",
           "persistent_bit",
           "update_bit",
           "stability",
           "stability_check",
           "age",
           "growth",
           "moisture",
           "stage",
           "liquid_depth",
           "fill_level",
           "extinguished",
           "infiniburn_bit",
           "occupied_bit",
           "has_book",
           "has_record",
           "deprecated",
           "wall_connection_type_north",
           "wall_connection_type_south",
           "wall_connection_type_east",
           "wall_connection_type_west",
           "wall_post_bit",
       })
    if (k == dyn) return true;
  return false;
}

bool hasStaticStates(const BlockState &expected) {
  const size_t n = std::min(expected.states.keys.size(), expected.states.items.size());
  for (size_t i = 0; i < n; ++i)
    if (!isDynamicStateKey(expected.states.keys[i])) return true;
  return false;
}

bool statesMatch(const BlockState &expected, const View &view, const nbt::Tag &actualStates) {
  const size_t n = std::min(expected.states.keys.size(), expected.states.items.size());
  for (size_t i = 0; i < n; ++i) {
    const std::string &key = expected.states.keys[i];
    if (isDynamicStateKey(key)) continue;
    const nbt::Tag &wantTag = expected.states.items[i];
    const nbt::Tag *gotTag = findState(actualStates, key);
    if (!gotTag) continue;  // unknown/unreadable state on this game version: never false-positive
    orient::StateValue v;
    if (wantTag.type == nbt::Type::String) {
      v.isText = true;
      v.s = wantTag.s;
    } else if (isIntTag(wantTag.type)) {
      v.isText = false;
      v.i = static_cast<int>(wantTag.i);
    } else {
      continue;
    }
    orient::transformState(expected.name, key, v, view.rotation, view.mirror);
    if (v.isText) {
      if (gotTag->type == nbt::Type::String && gotTag->s != v.s) return false;
    } else {
      if (isIntTag(gotTag->type) && static_cast<int>(gotTag->i) != v.i) return false;
    }
  }
  return true;
}

Cell classify(bool wantsBlock, bool worldClear, bool sameType, bool sameState) {
  if (!wantsBlock) return worldClear ? Cell::Skip : Cell::Extra;
  if (worldClear) return Cell::Missing;
  if (!sameType) return Cell::WrongType;
  return sameState ? Cell::Correct : Cell::WrongState;
}

void Scanner::count(Cell c, int delta) {
  size_t *n = c == Cell::Missing || c == Cell::NeedsWater ? &counts_.missing : c == Cell::Correct ? &counts_.correct
              : c == Cell::WrongType ? &counts_.wrongType : c == Cell::WrongState ? &counts_.wrongState
              : c == Cell::Extra ? &counts_.extra : nullptr;
  if (n) *n += delta;
}

void Scanner::reset(size_t cells) {
  states_.assign(cells, Cell::Skip);
  counts_ = {};
  cursor_ = sweeps_ = 0;
}

bool Scanner::set(size_t i, Cell c) {
  if (states_[i] == c) return false;
  count(states_[i], -1), count(c, +1);
  states_[i] = c;
  return true;
}

std::array<float, 3> markerColor(Cell kind) {
  switch (kind) {
  case Cell::WrongType: return {1.0f, 0.2f, 0.2f};
  case Cell::WrongState: return {1.0f, 0.88f, 0.15f};
  default: return {1.0f, 0.2f, 0.9f};
  }
}

Markers buildMarkers(const std::vector<Marked> &cells, size_t maxCells) {
  // Face corners as bit patterns of (x, y, z) in the unit cube: down, up, north, south, west, east.
  static constexpr int kFace[6][4][3] = {{{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}, {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}},
                                         {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}}, {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}},
                                         {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}}, {{1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}}};
  static constexpr int kEdge[12][2][3] = {{{0, 0, 0}, {1, 0, 0}}, {{1, 0, 0}, {1, 0, 1}}, {{1, 0, 1}, {0, 0, 1}},
                                          {{0, 0, 1}, {0, 0, 0}}, {{0, 1, 0}, {1, 1, 0}}, {{1, 1, 0}, {1, 1, 1}},
                                          {{1, 1, 1}, {0, 1, 1}}, {{0, 1, 1}, {0, 1, 0}}, {{0, 0, 0}, {0, 1, 0}},
                                          {{1, 0, 0}, {1, 1, 0}}, {{1, 0, 1}, {1, 1, 1}}, {{0, 0, 1}, {0, 1, 1}}};
  constexpr float kGrow = 0.004f;  // just outside the block so its own faces don't flicker through
  Markers out;
  size_t n = 0;
  for (const Marked &m : cells) {
    if (m.kind != Cell::WrongType && m.kind != Cell::WrongState && m.kind != Cell::Extra) continue;
    if (n++ >= maxCells) break;
    auto p = [&](const int c[3]) {
      return Vec3f{m.x - kGrow + c[0] * (1 + 2 * kGrow), m.y - kGrow + c[1] * (1 + 2 * kGrow), m.z - kGrow + c[2] * (1 + 2 * kGrow)};
    };
    const auto col = markerColor(m.kind);
    for (const auto &f : kFace) {
      Quad q{{p(f[0]), p(f[1]), p(f[2]), p(f[3])}, col[0], col[1], col[2]};
      out.quads.push_back(q);
      out.quads.push_back({{q.v[3], q.v[2], q.v[1], q.v[0]}, col[0], col[1], col[2]});
    }
    for (const auto &e : kEdge) out.lines[markerSlot(m.kind)].push_back({p(e[0]), p(e[1])});
  }
  return out;
}

}  // namespace bematica::verify
