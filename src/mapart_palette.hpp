#pragma once

#include <array>
#include <cstdint>

namespace bematica::mapart {
// Minecraft Wiki, https://minecraft.wiki/w/Map_item_format (base colors, tints and map colors).
// Opaque blocks with stable top colors only. Biome-tinted grass, foliage and water are excluded.
// All choices stay in place without permanent support. Sand, gravel, powder and carpets need
// support beneath them and are deliberately omitted. BlockMap resolves these names to Bedrock states.
struct Color {
  uint32_t rgb;
  const char *block;
  const char *alternative = nullptr;
};
inline constexpr Color colors[] = {
    {0x7fb238, "slime_block"}, {0xff0000, "redstone_block"},
    {0xf7e9a3, "sandstone", "birch_planks"}, {0xa0a0ff, "packed_ice", "blue_ice"},
    {0xa7a7a7, "iron_block"}, {0xffffff, "white_wool", "white_concrete"},
    {0xa4a8b8, "clay"}, {0x976d4d, "dirt", "granite"}, {0x707070, "stone", "cobblestone"},
    {0x8f7748, "oak_planks", "bookshelf"}, {0xfffcf5, "quartz_block", "smooth_quartz"},
    {0xd87f33, "orange_concrete", "orange_wool"}, {0xb24cd8, "magenta_concrete", "magenta_wool"},
    {0x6699d8, "light_blue_concrete", "light_blue_wool"}, {0xe5e533, "yellow_concrete", "yellow_wool"},
    {0x7fcc19, "lime_concrete", "lime_wool"}, {0xf27fa5, "pink_concrete", "pink_wool"},
    {0x4c4c4c, "gray_concrete", "gray_wool"}, {0x999999, "light_gray_concrete", "light_gray_wool"},
    {0x4c7f99, "cyan_concrete", "cyan_wool"}, {0x7f3fb2, "purple_concrete", "purple_wool"},
    {0x334cb2, "blue_concrete", "blue_wool"}, {0x664c33, "brown_concrete", "brown_wool"},
    {0x667f33, "green_concrete", "green_wool"}, {0x993333, "red_concrete", "red_wool"},
    {0x191919, "black_concrete", "black_wool"}, {0xfaee4d, "gold_block"}, {0x5cdbd5, "diamond_block"},
    {0x4a80ff, "lapis_block"}, {0x00d93a, "emerald_block"}, {0x815631, "spruce_planks"},
    {0x700200, "netherrack", "nether_bricks"},
    {0xd1b1a1, "white_terracotta", "calcite"}, {0x9f5224, "orange_terracotta"},
    {0x95576c, "magenta_terracotta"}, {0x706c8a, "light_blue_terracotta"}, {0xba8524, "yellow_terracotta"},
    {0x677535, "lime_terracotta"}, {0xa04d4e, "pink_terracotta"}, {0x392923, "gray_terracotta"},
    {0x876b62, "light_gray_terracotta"}, {0x575c5c, "cyan_terracotta"}, {0x7a4958, "purple_terracotta"},
    {0x4c3e5c, "blue_terracotta"}, {0x4c3223, "brown_terracotta"}, {0x4c522a, "green_terracotta"},
    {0x8e3c2e, "red_terracotta"}, {0x251610, "black_terracotta"},
    {0xbd3031, "crimson_nylium"}, {0x943f61, "crimson_planks"}, {0x5c191d, "crimson_hyphae"},
    {0x167e86, "warped_nylium"}, {0x3a8e8c, "warped_planks"}, {0x562c3e, "warped_hyphae"},
    {0x14b485, "warped_wart_block"}, {0x646464, "cobbled_deepslate"}, {0xd8af93, "raw_iron_block"},
    {0x7fa796, "verdant_froglight"}};
}  // namespace bematica::mapart
