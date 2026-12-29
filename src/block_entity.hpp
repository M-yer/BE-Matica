#pragma once

#include "mcstructure.hpp"

#include <cmath>
#include <optional>

namespace bematica {

inline constexpr const char *dyeNames[] = {"white",  "orange", "magenta", "light_blue", "yellow", "lime",  "pink", "gray",
                                           "silver", "cyan",   "purple",  "blue",       "brown",  "green", "red",  "black"};

enum class EntityKind { None, Chest, Shulker, Sign, Bed, Head, Frame };

inline EntityKind entityKind(std::string_view name) {
  if (name.starts_with("minecraft:"))
    name.remove_prefix(10);
  if (name.find(':') != name.npos)
    return EntityKind::None;
  if (name == "chest" || name == "ender_chest" || name == "trapped_chest" || name.ends_with("copper_chest"))
    return EntityKind::Chest;
  if (name.ends_with("shulker_box"))
    return EntityKind::Shulker;
  if (name == "sign" || name.ends_with("_sign"))
    return EntityKind::Sign;
  if (name == "bed" || name.ends_with("_bed"))
    return EntityKind::Bed;
  if (name == "skull" || name.ends_with("_skull") || (name.ends_with("_head") && name != "piston_head"))
    return EntityKind::Head;
  if (name == "frame" || name == "glow_frame")
    return EntityKind::Frame;
  return EntityKind::None;
}

inline std::optional<double> number(const nbt::Tag &tag, const char *key) {
  if (const auto *v = tag.get(key)) {
    if (v->type >= nbt::Type::Byte && v->type <= nbt::Type::Long)
      return double(v->i);
    if ((v->type == nbt::Type::Float || v->type == nbt::Type::Double) && std::isfinite(v->f))
      return v->f;
  }
  return {};
}

} // namespace bematica
