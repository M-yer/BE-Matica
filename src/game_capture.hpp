#pragma once

// Offsets for the capture and material-list features, read from the ItemStackBase constructor (1.26.66.1; unchanged in 1.26.70.3).
// Kept apart from game.hpp, which a game-version port rewrites; re-check with it.
//
// Not an offset but worth knowing: BlockSource::getBlock calls the vtable function `LevelChunk *getChunk(const ChunkPos &)`
// (1.26.66.1: slot 0x148, ChunkPos = {x >> 4, z >> 4}) and returns the air block when it gives null, so air from an
// unloaded chunk looks exactly like real air. hologram.cpp reads the slot out of getBlock's own code (chunkSlotOf).
namespace bematica::game::off {
// ItemStackBase: the stack's count, a uint8.
constexpr unsigned ItemStack_count = 0x22;
}  // namespace bematica::game::off
