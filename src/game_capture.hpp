#pragma once

// Offsets for the capture and material-list features, statically verified on MC 1.26.70.3 arm64:
// - ItemStackBase::init (0xffe7f08): `strb w8, [x0, #0x22]` -> ItemStack_count = 0x22.
// - BlockSource::getBlock (0xfc9f8c4): calls vtable slot 0x150 (was 0x148 on 1.26.66.1) for
//   `LevelChunk *getChunk(const ChunkPos &)` (`ChunkPos = {x >> 4, z >> 4}`). Decoded dynamically by
//   game::decodeChunkSlot() in hologram.cpp so minor slot shifts don't break capture.
// Kept apart from game.hpp, which a game-version port rewrites; re-check with it.
namespace bematica::game::off {
// ItemStackBase: the stack's count, a uint8.
constexpr unsigned ItemStack_count = 0x22;
}  // namespace bematica::game::off
