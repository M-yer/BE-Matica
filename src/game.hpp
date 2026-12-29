#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <cstddef>

// Minecraft internals BE-Matica relies on. Found for Minecraft Bedrock 1.26.70.3 (Android arm64).
// Signatures and offsets break on game updates: re-check all of them together.
namespace bematica::game {

namespace sig {
// LevelRenderer::renderLevel(ScreenContext&, FrameRenderObject&)
constexpr const char *RenderLevel =
    "FF 83 07 D1 EE AB 00 FD ED B3 15 6D EB AB 16 6D E9 A3 17 6D FD FB 18 A9";
// RenderLevel minus its first 16 bytes, which another mod's inline hook may have overwritten.
constexpr const char *RenderLevelTail =
    "E9 A3 17 6D FD FB 18 A9 FC CF 00 F9 FA 67 1A A9 F8 5F 1B A9 F6 57 1C A9 F4 4F 1D A9 FD 23 06 91 57 D0 3B D5";
constexpr uintptr_t RenderLevelTailOffset = 16;
// Tessellator::begin(name, primitive mode, vertex count, build face data)
constexpr const char *TessellatorBegin = "FD 7B BC A9 F8 5F 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 08 60 4A 39";
// Tessellator::color(r, g, b, a)
constexpr const char *TessellatorColor = "E8 6F A8 52 0C 50 49 39 04 01 27 1E 00 08 24 1E 21 08 24 1E 42 08 24 1E";
// Tessellator::vertex(x, y, z)
constexpr const char *TessellatorVertex =
    "FF C3 02 D1 EA 1B 00 FD E9 23 04 6D FD 7B 05 A9 FC 6F 06 A9 FA 67 07 A9 F8 5F 08 A9 F6 57 09 A9 F4 4F 0A A9 FD 43 "
    "01 91 5B D0 3B D5 68 17 40 F9";
// MeshHelpers::renderMeshImmediately(ScreenContext&, Tessellator&, const MaterialPtr&, ...)
constexpr const char *RenderMeshImmediately =
    "FD 7B BC A9 FC 5F 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 FF C3 09 D1 57 D0 3B D5 F6 03 00 AA";

// Easy Place
// GameMode::buildBlock(const BlockPos& clicked, uchar face, uchar hand, bool)
constexpr const char *BuildBlock =
    "FF C3 04 D1 FD 7B 0D A9 FC 73 00 F9 FA 67 0F A9 F8 5F 10 A9 F6 57 11 A9 F4 4F 12 A9 FD 43 03 91 5A D0 3B D5 F7 "
    "03 04 2A";
// GameMode::baseUseItem(ItemStack&): a tap that hits no block (aiming at air)
constexpr const char *BaseUseItem =
    "FD 7B BC A9 FC 5F 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 FF 83 0C D1 57 D0 3B D5 F4 03 00 AA E0 03 00 91 E8 16 40 F9 F5 03 02 2A F3 03 01 AA A8 83 1F F8 ? ? ? ? E0 A3 07 91";
// GameMode::useItemOn(ItemStack&, const BlockPos&, uchar face, const Vec3& clickPos, slot, const Block*, bool first)
// (GameMode vtable slot 0x70). Runs on the server for every block tap; it uses the clicked block (opens a barrel)
// unless the player sneaks with a non-empty hand. Sneak = MoveInputComponent input bit 0 or 18.
constexpr const char *UseItemOn =
    "FD 7B BA A9 FC 6F 01 A9 FA 67 02 A9 F8 5F 03 A9 F6 57 04 A9 F4 4F 05 A9 FD 03 00 91 FF 03 15 D1 E7 2B 00 B9 F4 03 "
    "00 AA";
// GameMode::destroyBlock(const BlockPos&, uchar face) (GameMode vtable slot 0x18; SurvivalMode tail-calls it).
// Unique (full and masked-16) in 1.26.70.3 (0xf99ce80) and 1.26.71.1 (0xf9c30d4).
constexpr const char *DestroyBlock =
    "FF 03 02 D1 FD 7B 04 A9 F8 5F 05 A9 F6 57 06 A9 F4 4F 07 A9 FD 03 01 91 58 D0 3B D5 F3 03 00 AA F4 03 02 2A 08 17 "
    "40 F9 F5 03 01 AA A8 83 1F F8 00 04 40 F9 ? ? ? ? 76 06 40 F9 F7 03 00 AA";
// GameMode::tick() (vtable slot 0x50, used in creative). Unique (full and masked-16) in 1.26.70.3 (0xf9a03dc) and 1.26.71.1 (0xf9c6630).
constexpr const char *GameModeTick =
    "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA 00 5C 40 F9 08 00 40 F9 08 11 40 F9 00 01 3F D6 60 26 40 BD 60 22 "
    "00 BD F3 0B 40 F9 FD 7B C2 A8 C0 03 5F D6";
// SurvivalMode::tick() (vtable slot 0x50, inlines GameMode::tick). Unique (full and masked-16) in 1.26.70.3 (0xf9a0dd0) and 1.26.71.1 (0xf9c7024).
constexpr const char *SurvivalModeTick =
    "FF 83 03 D1 FD 7B 0A A9 F7 5B 00 F9 F6 57 0C A9 F4 4F 0D A9 FD 83 02 91 55 D0 3B D5 F3 03 00 AA A8 16 40 F9 A8 83 "
    "1F F8 00 5C 40 F9 08 00 40 F9 08 11 40 F9 00 01 3F D6 60 26 40 BD 68 22 43 39 60 22 00 BD";
// BlockSource::getBlock(const BlockPos&)
constexpr const char *BlockSourceGetBlock =
    "FF 03 01 D1 FD 7B 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 43 00 91 56 D0 3B D5 C8 16 40 F9 E8 07 00 F9 28 04 40 B9 09 84 "
    "C0 79 1F 01 09 6B ? ? ? ? 09 80 C0 79 F3 03 00 AA";
// Returns the BlockType an ItemStack places (two-register struct, first is the BlockType)
constexpr const char *ItemBlockType =
    "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA ? ? ? ? ? ? ? ? E0 03 13 AA ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? 08 FD "
    "DF 08";
// Player's item in a hand (0 = main hand)
constexpr const char *HandItem = "28 1C 00 12 1F 05 00 71 ? ? ? ? 08 00 40 F9 01 39 41 F9 20 00 1F D6";
// PlayerInventory::selectSlot(int slot, ContainerID): switches the held hotbar slot like a tap on the hotbar (0 = inventory)
constexpr const char *SelectSlot =
    "FD 7B BB A9 FC 67 01 A9 F8 5F 02 A9 F6 57 03 A9 F4 4F 04 A9 FD 03 00 91 FF C3 09 D1 56 D0 3B D5 C8 16 40 F9 5F 1C 00 "
    "72 A8 83 1F F8 60 00 00 54";
// ItemStack::hasItem: true only when the stack's item has a legacy block (false for signs, doors, buckets...), see stackHasItem in easyplace.cpp.
constexpr const char *ItemStackHasItem =
    "08 04 40 F9 ? ? ? ? 08 01 40 F9 ? ? ? ? 08 A5 40 F9 1F 01 00 F1";
// Player::pick(const HitResult&, bool): builds the native picked ItemStack and sends BlockPickRequest.
constexpr const char *PickBlock =
    "FF C3 02 D1 FD 7B 07 A9 F7 43 00 F9 F6 57 09 A9 F4 4F 0A A9 FD C3 01 91 57 D0 3B D5 E8 16 40 F9 A8 83 1F F8 "
    "28 18 40 B9 08 11 00 51 1F 0D 00 31 ? ? ? ? F4 03 02 2A F5 03 01 AA F6 03 00 AA ? ? ? ? A8 1A 40 B9 F3 03 00 AA 1F 05 00 71";
// ItemStack::ItemStack(const ItemStack&): copy constructor (0x98-byte object, vtable first)
constexpr const char *ItemStackCopy =
    "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA ? ? ? ? ? ? ? ? ? ? ? ? 68 06 08 F8 E0 03 13 AA F3 0B 40 F9 FD "
    "7B C2 A8 ? ? ? ? FF 43 01 D1";
// ItemStack::ItemStack(const Block&, int count, const CompoundTag*): constructs in place (0x98 bytes). The bl to the
// ItemStackBase ctor is kept exact: it is what tells this ctor from its sibling ItemStack ctors.
constexpr const char *ItemStackFromBlock =
    "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA EA F8 FF 97 ? ? ? ?";
// ItemStack::ItemStack(string_view name, int count, int aux, const CompoundTag*): constructs in place (0x98 bytes) the
// stack of the item registered under a full name ("minecraft:spruce_door"). Doors, buckets and seeds are not block items,
// so the Block ctor above yields an empty stack for them. The bl is kept exact, like in the Block ctor.
constexpr const char *ItemStackFromName =
    "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA D6 F9 FF 97 ? ? ? ?";
// ServerPlayer's override of Player vtable slot 0xC8 (0xecdbe48 on 1.26.70.3; vtables 0x13d8fb80 / 0x13d93820).
// Runs on the server thread, `this` is the ServerPlayer. Masked-16 fallback also matches uniquely on 1.26.70.3.
constexpr const char *ServerPlayerTick =
    "FF C3 03 D1 FD 7B 0A A9 F9 5B 00 F9 F8 5F 0C A9 F6 57 0D A9 F4 4F 0E A9 FD 83 02 91 58 D0 3B D5 F3 03 00 AA 00 20 00 91 08 17 40 F9 A8 83 1F F8 ? ? ? ? ? ? ? ? E0 03 13 AA";
// Player::getPlayerGameType(): reads ActorGameTypeComponent from the ECS (-1 if absent); 5 (default) is resolved
// through the Level's vtable slot 0x470 (1.26.70.3). 0 survival, 1 creative, 2 adventure, 6 spectator.
constexpr const char *PlayerGameType =
    "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA 00 20 00 91 ? ? ? ? 1F 14 00 71";
// Returns the global block registry (the getter sits right before BlockLookupByName)
constexpr const char *BlockRegistry = "? ? ? ? ? ? ? ? C0 03 5F D6 E2 03 1F 2A E3 03 1F 2A E4 03 1F 2A";
// Looks up a BlockType by its full name (HashedString); old names like minecraft:grass resolve too
constexpr const char *BlockLookupByName =
    "E2 03 1F 2A E3 03 1F 2A E4 03 1F 2A ? ? ? ? FF 03 07 D1 FD 7B 17 A9";
// BlockChangeContext constructor for a command-style change (w0 = source id; returned through x8)
constexpr const char *BlockChangeContext =
    "29 00 80 52 1F A1 00 39 09 91 00 39 69 00 80 52 09 19 00 B9 49 00 80 52 1F E1 00 39 09 21 00 39 00 21 00 B9 C0 03 "
    "5F D6";
// BlockSource::setBlock(pos, block, flags, ActorBlockSyncMessage*, BlockChangeContext&): vtable slot 0x100 on 1.26.70
// (shifted +8 from 0xF8 alongside getChunk 0x148->0x150). The slot is compared with this code's address before calling.
constexpr const char *BlockSourceSetBlock =
    "FF 43 01 D1 FD 7B 02 A9 F5 1B 00 F9 F4 4F 04 A9 FD 83 00 91 55 D0 3B D5 E6 03 05 AA E5 03 04 AA A8 16 40 F9 A8 "
    "83 1F F8 FF FF 00 A9 E4 23 00 91 ? ? ? 94 F4 0B 40 F9 F3 03 00 2A";

// BlockState registry lookup: BlockState* f(const HashedString &name), reading the global name -> BlockState map.
// BlockState+8 is the id that keys BlockType's state map (+0x1B0); BlockState+0x18 is its HashedString name.
constexpr const char *BlockStateByName =
    "FD 7B BF A9 FD 03 00 91 E1 03 00 AA ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? 00 20 40 F9";

// Player-direction placement: BlockType vtable slot 0x280, `const Block* getPlacementBlock(const Actor& by, const BlockPos&,
// uchar face, const Vec3& click, int itemValue)`, called on the server thread by the block-item placement code.
// The base implementation (used by chest, furnace, smoker, blast furnace, campfire, lectern...) runs the block's trait
// callbacks (BlockTrait::PlacementDirection::UpdateCardinalGetPlacementBlockCallback) that read the actor's yaw.
constexpr const char *PlacementBase =
    "FD 7B BC A9 F8 5F 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 F6 03 01 AA E1 03 05 2A F3 03 04 AA F4 03 03 2A F5 03 "
    "02 AA F7 03 00 AA ? ? ? ? E8 02 41 F9 1F 00 00 F1 01 01 80 9A ? ? ? ? F8 06 41 F9 F7 0A 41 F9";
// BarrelBlock's own override (default block + facing from the actor via Direction helpers). Its body is duplicated by
// another class, so the signature starts in the code before it; PlacementBarrelOffset is the distance to the function.
constexpr const char *PlacementBarrel =
    "74 1E 00 12 ? ? ? ? 09 1C 40 92 CA 00 80 52 9F 16 00 71 68 00 80 52 ? ? ? ? ? ? ? ? 29 2D AA 9B 08 81 93 1A 08 "
    "1D 40 92 20 69 68 38 F4 4F 41 A9 FD 7B C2 A8 C0 03 5F D6 FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 F3 03 01 2A 01 A0 "
    "4E 39 E0 03 02 AA 74 1E 00 12 ? ? ? ? 09 1C 40 92 CA 00 80 52 9F 16 00 71 68 00 80 52 ? ? ? ? ? ? ? ? 29 2D AA "
    "9B 08 81 93 1A 08 1D 40 92 20 69 68 38 F4 4F 41 A9 FD 7B C2 A8 C0 03 5F D6 FD 7B BD A9 F5 0B 00 F9 F4 4F 02 A9 "
    "FD 03 00 91 F4 03 02 AA F5 03 01 AA F3 03 00 AA ? ? ? ? ? ? ? ? 60 AE 43 BD F3 03 00 AA E0 03 15 AA E1 03 14 AA "
    "? ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? ? 0A 1C 40 92 ? ? ? ? ? ? ? ? 88 DA 40 F9 22 69 6A 38";
constexpr uintptr_t PlacementBarrelOffset = 144;
// DispenserBlock's override, shared by the dropper.
constexpr const char *PlacementDispenser =
    "FD 7B BD A9 F5 0B 00 F9 F4 4F 02 A9 FD 03 00 91 00 E4 00 2F F3 03 00 AA E0 03 01 AA E1 03 02 AA ? ? ? ? F5 03 00 2A E0 03 13 AA ? ? ? ? 14 34 40 F9 ? ? ? ? ? ? ? ? ? ? ? ? F3 03 00 AA 89 DA 40 F9 ? ? ? ? 8A C2 06 91 0B 01 80 52 E8 03 0A AA 2C 11 40 F9 9F 01 01 EB 6C 31 9F 9A 08 31 89 9A 29 69 6C F8 ? ? ? ? 1F 01 0A EB ? ? ? ? 09 11 40 F9 3F 00 09 EB ? ? ? ? A2 1E 00 12 E0 03 14 AA ? ? ? ? ? ? ? ? F4 4F 42 A9 F5 0B 40 F9 FD 7B C3 A8 C0 03 5F D6 88 0E 05 91 89 16 45 39 08 01 40 79 08 41 09 2A ? ? ? ? E0 03 14 AA F4 4F 42 A9 F5 0B 40 F9 FD 7B C3 A8 ? ? ? ? 00 A1 00 91 A2 1E 00 12 E1 03 03 2A 83 A2 07 91 ? ? ? ? ? ? ? ? E0 03 13 AA F4 4F 42 A9 F5 0B 40 F9 FD 7B C3 A8 C0 03 5F D6 FD 7B BD A9";

// Textured hologram (experimental)
// BlockTessellator::BlockTessellator(BlockSource*) — the object is kBlockTessellatorSize bytes
constexpr const char *BlockTessellatorCtor =
    "FF 43 03 D1 FD 7B 07 A9 FC 6F 08 A9 FA 67 09 A9 F8 5F 0A A9 F6 57 0B A9 F4 4F 0C A9 FD C3 01 91 5B D0 3B D5 F3 03 00 "
    "AA 16 B0 05 91";
// BlockTessellator::appendTessellatedBlock(Tessellator&, const Block&): one block at the tessellator's offset
constexpr const char *AppendTessellatedBlock =
    "FF 83 07 D1 E9 23 17 6D FD 7B 18 A9 FC 6F 19 A9 FA 67 1A A9 F8 5F 1B A9 F6 57 1C A9 F4 4F 1D A9 FD 03 06 91 5C D0 3B D5";
// The four below draw a block the way the world does (shape, facing, redstone connections). Each matches once on
// 1.26.70.3 and 1.26.71.1; textured.cpp checks the neighbour grid layout before writing to it.
// LevelRenderer's own BlockTessellator, bound to the player's BlockSource: f(LevelRenderer*)
constexpr const char *WorldBlockTessellator =
    "FD 7B BD A9 F5 0B 00 F9 F4 4F 02 A9 FD 03 00 91 F3 03 00 AA 00 EC 41 F9 08 00 40 F9 08 5D 40 F9";
// Clears the tessellator's 20^3 neighbour grid and moves it to start 2 blocks before `origin`: f(BlockTessellator*, const BlockPos&)
constexpr const char *BlockTessellatorPrepare =
    "FD 7B BD A9 F5 0B 00 F9 F4 4F 02 A9 FD 03 00 91 29 28 40 29 0B 04 40 F9 2C 08 40 B9 08 A5 88 52 F3 03 00 AA 15 00 "
    "08 8B E1 1F 80 52 29 09 00 51";
// BlockTessellator::tessellateInWorld(Tessellator&, const Block&, const BlockPos&, bool)
constexpr const char *TessellateInWorld =
    "FF 83 06 D1 FD 7B 14 A9 FC 6F 15 A9 FA 67 16 A9 F8 5F 17 A9 F6 57 18 A9 F4 4F 19 A9 FD 03 05 91 5A D0 3B D5 F7 03 "
    "04 2A F4 03 03 AA 48 17 40 F9";
// Render layer of a Block: f(const Block&)
constexpr const char *BlockRenderLayer =
    "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 F3 03 00 AA ? ? ? ? ? ? ? ? F4 03 00 AA E0 03 13 AA ? ? ? ? ? ? ? ? 68 36 40 "
    "F9 00 09 45 39 F4 4F 41 A9 FD 7B C2 A8 C0 03 5F D6 E0 03 14 AA F4 4F 41 A9 FD 7B C2 A8 ? ? ? ? FD 7B BD A9";
// Material group lookup by name, returning a MaterialPtr
constexpr const char *MaterialGroupGet = "E2 03 01 AA 01 80 00 91 E0 03 08 AA ? ? ? ? FF C3 01 D1 FD 7B 01 A9";
// mce::Mesh render: (mesh, context, material, start, count, textures, ...)
constexpr const char *MeshRender =
    "FF C3 07 D1 FD 7B 1A A9 FC DB 00 F9 F8 5F 1C A9 F6 57 1D A9 F4 4F 1E A9 FD 83 06 91 00 E4 00 6F 54 D0 3B D5 F5 43 01 91";
// Code that loads the global material group (adrp + add at MaterialGroupRefAdrp) to create "entity_alphablend"
constexpr const char *MaterialGroupRef =
    "E8 62 D3 F2 C8 DA F6 F2 A8 27 3C A9 28 02 80 52 A8 03 1D F8 28 00 80 52";
constexpr uintptr_t MaterialGroupRefAdrp = 0x1C;
// Tessellator::end(Tessellator&, mode, name, nameLen, flag) -> mce::Mesh through x8; "Untagged Tessellator Mesh" callers pass mode 0, flag 0
constexpr const char *TessellatorEnd =
    "FD 7B BB A9 FC 67 01 A9 F8 5F 02 A9 F6 57 03 A9 F4 4F 04 A9 FD 03 00 91 FF 03 0A D1 58 D0 3B D5 F4 03 08 AA";
// mce::Mesh::~Mesh()
constexpr const char *MeshDtor = "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 F3 03 00 AA ? ? ? ? 60 26 41 F9";
// mce::Mesh::isValid() (has at least one draw range)
constexpr const char *MeshValid = "09 A0 45 A9 08 01 09 CB 69 55 95 52 08 FD 42 D3 49 55 B5 72 08 7D 09 1B";
// Builds a texture holder through x8 (variant at +0x10, index at +0x28).
constexpr const char *TextureVariantWrap =
    "FF 03 01 D1 FD 7B 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 43 00 91 55 D0 3B D5 F3 03 08 AA A8 16 40 F9 F4 03 13 AA E8 07 00 F9 08 00 80 12 56 18 40 B9";
// Virtual identity signatures statically verified on 1.26.70.3 via .rela.dyn:
// - LevelHitResult (0xfc381ec): vtable slot 0xA80 on ClientLevel, ServerLevel, and Level (3/3 refs).
// - DimensionIdentity (0x104796cc): vtable slot 0x28 on Dimension subclasses (5 refs).
// - PlayerInventoryIdentity (0xfadb6c8): vtable slot 0x8 (deleting dtor) on PlayerInventory (1 ref).
// - InventorySetItem (0xfafedb8): vtable slot 0x68 thunk on Inventory (1 ref; getItem at 0x40).
constexpr const char *LevelHitResult =
    "00 E8 40 F9 C0 03 5F D6 00 E8 40 F9 ? ? ? ? FD 7B BD A9 F6 57 01 A9";
constexpr const char *DimensionIdentity =
    "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 09 F4 41 F9 0A 00 40 F9 E8 03 03 AA";
constexpr const char *PlayerInventoryIdentity =
    "FF 43 01 D1 FD 7B 01 A9 F7 13 00 F9 F6 57 03 A9 F4 4F 04 A9 FD 43 00 91 55 D0 3B D5 F3 03 00 AA A8 16 40 F9 E8 07 00 F9 ? ? ? ? ? ? ? ? 00 70 40 F9";
constexpr const char *InventorySetItem =
    "08 00 40 F9 E3 03 1F 2A 04 39 40 F9 80 00 1F D6 FD 7B BA A9 FC 6F 01 A9 FA 67 02 A9 F8 5F 03 A9 F6 57 04 A9 F4 4F 05 A9 FD 03 00 91 FF 43 11 D1";

// Restock (client ItemStackRequest via ItemStackNetManagerClient; each verified 1/1 unique on 1.26.70.3 and 1.26.71.1).
// ItemStackNetManagerClient::initOpenContainer(BlockSource&, const FullContainerName&, const ContainerWeakRef&)
// Also uniquely identifies ItemStackNetManagerClient's vtable at slot 0x40 (1 ref in .rela.dyn).
constexpr const char *ItemStackNetManagerInitOpenContainer =
    "FF 83 05 D1 FD 7B 10 A9 FC 6F 11 A9 FA 67 12 A9 F8 5F 13 A9 F6 57 14 A9 F4 4F 15 A9 FD 03 04 91 5C D0 3B D5 F6 03 "
    "03 AA F4 03 02 AA 88 17 40 F9";
// ItemStackNetManagerClient::_beginRequest(uint8_t)
constexpr const char *ItemStackNetManagerBeginRequest =
    "FF 83 01 D1 FD 7B 03 A9 F6 57 04 A9 F4 4F 05 A9 FD C3 00 91 54 D0 3B D5 F3 03 00 AA 88 16 40 F9 A8 83 1F F8 08 1C "
    "40 F9";
// ItemStackNetManagerClient::addRequestAction(std::unique_ptr<ItemStackRequestAction>&)
constexpr const char *ItemStackNetManagerAddAction =
    "FF 83 03 D1 FD 7B 09 A9 FA 67 0A A9 F8 5F 0B A9 F6 57 0C A9 F4 4F 0D A9 FD 43 02 91 57 D0 3B D5 F3 03 01 AA F4 03 "
    "00 AA";
// ItemStackNetManagerClient::_endRequest wrapper: closes the active request and queues it into mPendingRequests (+0x68).
constexpr const char *ItemStackNetManagerEndRequest =
    "FF 43 01 D1 FD 7B 02 A9 F5 1B 00 F9 F4 4F 04 A9 FD 83 00 91 54 D0 3B D5 F3 03 00 AA 88 16 40 F9 A8 83 1F F8 E8 43 "
    "00 91";
// ItemStackNetManagerClient::flushPendingRequests(): builds ItemStackRequestPacket and sends via Player::sendNetworkPacket.
constexpr const char *ItemStackNetManagerFlush =
    "FF C3 02 D1 FD 7B 07 A9 F7 43 00 F9 F6 57 09 A9 F4 4F 0A A9 FD C3 01 91 56 D0 3B D5 C8 16 40 F9 A8 83 1F F8 08 34 "
    "40 F9";
// Allocates and constructs std::unique_ptr<ItemStackRequestActionPlace>(amount, src, dst) using the game's operator new.
constexpr const char *MakePlaceAction =
    "FD 7B BC A9 F7 0B 00 F9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 F3 03 00 AA 00 0C 80 52 F5 03 03 AA F6 03 02 AA F7 03 "
    "01 2A ? ? ? ? F4 03 00 AA E1 03 17 2A E2 03 16 AA E3 03 15 AA ? ? ? ? 74 02 00 F9 F4 4F 43 A9 F7 0B 40 F9 F6 57 42 "
    "A9 FD 7B C4 A8 C0 03 5F D6 F3 03 00 AA E0 03 14 AA ? ? ? ? E0 03 13 AA ? ? ? ? FD 7B BC A9 F7 0B 00 F9 F6 57 02 A9 "
    "F4 4F 03 A9 FD 03 00 91 F3 03 00 AA 00 0C 80 52";

// Shulker box refill (own worlds only; each verified 1/1 unique on 1.26.70.3 and 1.26.71.1).
// ItemStack::ItemStack(): default-constructs an empty 0x98-byte ItemStack in place.
constexpr const char *ItemStackDefaultCtor =
    "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA EA F8 FF 97 ? ? ? ? ? ? ? ? 68 06 08 F8 E0 03 13 AA F3 0B 40 F9 FD "
    "7B C2 A8 ? ? ? ? FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA 28 F9 FF 97";
// ItemStackBase::load(const CompoundTag&): populates an ItemStack from a saved item NBT CompoundTag.
constexpr const char *ItemStackBaseLoad =
    "FF 03 04 D1 FD 7B 0A A9 FC 6F 0B A9 FA 67 0C A9 F8 5F 0D A9 F6 57 0E A9 F4 4F 0F A9 FD 83 02 91 5B D0 3B D5 F4 03 "
    "01 AA";
// CompoundTag::getList(std::string_view key): returns mutable ListTag* (or nullptr if absent or not Tag::List).
constexpr const char *CompoundTagGetList =
    "FF 03 01 D1 FD 7B 02 A9 F4 4F 03 A9 FD 83 00 91 54 D0 3B D5 F3 03 00 AA 00 20 00 91 88 16 40 F9 A8 83 1F F8 E1 8B "
    "00 A9 E1 23 00 91 ? ? ? ? 68 42 00 91 1F 01 00 EB ? ? ? ? 08 60 40 B9 09 E0 00 91 1F 25 00 71 20 01 9F 9A 88 16 40 "
    "F9 A9 83 5F F8 1F 01 09 EB ? ? ? ? F4 4F 43 A9 FD 7B 42 A9 FF 03 01 91 C0 03 5F D6 E0 03 1F AA 88 16 40 F9 A9 83 5F "
    "F8 1F 01 09 EB ? ? ? ? ? ? ? ? FF 03 01 D1 FD 7B 02 A9 F4 4F 03 A9 FD 83 00 91 54 D0 3B D5";
// Command building (each signature verified 1/1 unique on 1.26.70.3 and 1.26.71.1).
// Player::getCommandPermissionLevel(): reads AbilitiesComponent (0x68b75d48) and returns uint8 CommandPermissionLevel
// (0 Any, 1 GameDirectors/operator, 2 Admin, 3 Host, 4 Owner). Preceded by the sibling epilogue; offset +0x20.
constexpr const char *PlayerCommandPermissionLevel =
    "1F 01 09 EB ? ? ? ? F4 4F 45 A9 F5 23 40 F9 FD 7B 43 A9 FF 83 01 91 C0 03 5F D6 ? ? ? ? FD 7B BF A9 FD 03 00 91 "
    "09 08 40 F9 0A A9 8B 52 EA 16 AD 72 2B A1 43 A9 08 01 0B CB 08 FD 43 D3 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B "
    "0D 0C 8B 2C 29 40 F9 6B 01 40 F9";
constexpr uintptr_t PlayerCommandPermissionLevelOffset = 0x20;
// Level::hasCommandsEnabled(): Level vtable slot 0x148 (shared across ClientLevel, ServerLevel, Level).
constexpr const char *LevelHasCommandsEnabled =
    "FD 7B BF A9 FD 03 00 91 08 00 40 F9 08 BD 42 F9 00 01 3F D6 FD 7B C1 A8 ? ? ? ? FD 7B BF A9 FD 03 00 91 08 00 "
    "40 F9 08 BD 42 F9 00 01 3F D6 FD 7B C1 A8 ? ? ? ? FD 7B BE A9 F3 0B 00 F9";
// Level::getPacketSender(): Level vtable slot 0xA48 (shared across ClientLevel, ServerLevel, Level).
constexpr const char *LevelGetPacketSender =
    "08 14 40 F9 ? ? ? ? 08 01 40 39 ? ? ? ? 00 1C 40 F9 C0 03 5F D6 ? ? ? ? C9 1B 98 52 ? ? ? ? A9 D5 BB 72 09 01 "
    "00 B9 00 1C 40 F9 C0 03 5F D6 FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 F3 03 08 AA 09 00 41 F9";
// CommandRequestPacket::CommandRequestPacket(CommandRequestPacketPayload&&): constructs a 0x8C-byte packet in place.
constexpr const char *CommandRequestPacketCtor =
    "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 ? ? ? ? 1F 20 00 79 F4 03 01 AA ? ? ? ? ? ? ? ? ? ? ? ? 1F FC 01 A9 F3 03 "
    "00 AA 00 04 00 FD 1F 28 00 B9 08 00 00 F9 28 08 40 F9 20 00 C0 3D 08 20 00 F9 00 0C 80 3D 3F FC 00 A9 3F 84 01 "
    "F8 00 20 01 91 ? ? ? ? 88 52 41 39 89 52 40 B9 68 12 02 39 A8 00 80 52 69 82 00 B9 68 8A 00 B9";
// MinecraftCommands::handleOutput(const CommandOrigin&, const CommandOutput&): fires on the client when a
// CommandOutputPacket arrives from a remote server, and on the local server thread in singleplayer/host worlds.
constexpr const char *HandleCommandOutput =
    "FF C3 06 D1 FD 7B 16 A9 FC BB 00 F9 F8 5F 18 A9 F6 57 19 A9 F4 4F 1A A9 FD 83 05 91 58 D0 3B D5 F5 03 00 AA E0 "
    "03 01 AA 08 17 40 F9 F3 03 02 AA F4 03 01 AA A8 83 1F F8 28 00 40 F9 08 59 40 F9 00 01 3F D6 A9 06 40 F9 F6 03 "
    "00 AA 28 01 40 F9 E0 03 09 AA 0A 0D 40 F9";
}  // namespace sig

namespace off {
constexpr unsigned LevelRenderer_levelRendererPlayer = 0x440;
constexpr unsigned LevelRendererPlayer_cameraPos = 0x628;          // Vec3, world position of the camera
constexpr unsigned LevelRendererPlayer_selectionOverlayMat = 0x1030;  // MaterialPtr, translucent faces
constexpr unsigned LevelRendererPlayer_selectionBoxMat = 0x1090;      // MaterialPtr, lines
constexpr unsigned ScreenContext_colorHolder = 0x30;                // float[4] tint applied to meshes
constexpr unsigned ScreenContext_tessellator = 0xB0;
constexpr unsigned Tessellator_colors = 0x70;             // std::vector<uint32_t>, ABGR per vertex
constexpr unsigned BlockTessellator_region = 0x8;         // BlockSource*
constexpr unsigned BlockTessellator_renderLayer = 0x78;   // int
constexpr unsigned BlockTessellator_gridMin = 0x680;      // BlockPos of the neighbour grid's first cell
constexpr unsigned BlockTessellator_gridRegion = 0x690;   // BlockSource*
constexpr unsigned BlockTessellator_gridLight = 0x698;    // uint16_t[8000], high byte 0xFF = not looked up yet
constexpr unsigned BlockTessellator_gridBlocks = 0x4518;  // const Block*[8000], index (x * 20 + y) * 20 + z
constexpr unsigned BlockTessellator_gridConnect = 0x13F18;  // the same, read by connections (redstone, fences)
constexpr unsigned Tessellator_useTransform = 0x210;  // bool: Tessellator::vertex multiplies by the matrix below (26.60.4 0xac2aca0)
constexpr unsigned Tessellator_transform = 0x214;     // mat4, column-major, applied before scale + postTransformOffset
constexpr unsigned Tessellator_postTransformOffset = 0x1CC;         // Vec3
constexpr unsigned GameMode_player = 0x8;
// ECS (EnTT): Actor+0x8 is its EntityContext {.., registry* at +0x8, entity id at +0x10}. Component pools are found
// by FNV-1a(type name) in a dense map in the registry; see moveInputOf in easyplace.cpp (read at lib+0xfaad060).
constexpr unsigned Actor_entityContext = 0x8;
constexpr uint32_t MoveInputComponent_hash = 0x018B1887;
constexpr size_t MoveInputComponent_size = 100;  // starts with the input-state bitset (uint32 words)
constexpr unsigned GameMode_hasAltHit = 0x41;   // bool: the hit position below is in use
constexpr unsigned GameMode_altHitPos = 0x6C;   // Vec3
constexpr unsigned Level_vtGetHitResult = 0xA80; // vtable byte offset
constexpr unsigned HitResult_rayStart = 0x0, HitResult_rayDir = 0xC;  // Vec3 each: the player's aim ray
constexpr unsigned HitResult_type = 0x18, HitResult_face = 0x1C, HitResult_pos = 0x20, HitResult_hitPos = 0x2C;
constexpr unsigned Block_blockType = 0x68;
constexpr unsigned Block_data = 0x130;              // uint16 permutation index into BlockType::permutations (moved from 0x128 in 1.26.70)
constexpr unsigned BlockType_stateMap = 0x1B0;      // std::map<uint64_t, StateDesc> root node (key +0x20, StateDesc +0x28)
constexpr unsigned BlockType_permutations = 0x1E8;  // std::vector<Block*>, one per combination of block states
constexpr unsigned BlockType_defaultState = 0x200;  // Block* default permutation (BlockType::getDefaultState)
constexpr unsigned BlockState_id = 0x8;             // uint64 registry id keying BlockType_stateMap
constexpr unsigned BlockState_hash = 0x18;          // HashedString name hash (first word of BlockState::mName)
constexpr unsigned BlockSource_vtSetBlock = 0x100;  // vtable byte offset (shifted +8 from 0xF8 in 1.26.70)
constexpr unsigned PlayerInventory_selectedSlot = 0x10;
constexpr unsigned PlayerInventory_container = 0xB8;  // selectSlot reads it for the slot count and getItem
constexpr unsigned Container_vtGetItem = 0x40;  // vtable byte offset: ItemStack* getItem(int slot)
constexpr unsigned Container_vtSetItem = 0x68;  // vtable byte offset: setItem(int slot, const ItemStack&); Inventory's is a thunk to setItemWithForceBalance
constexpr size_t ItemStack_size = 0x98;
constexpr unsigned ItemStack_item = 0x8;      // ItemStackBase: pointer to a holder whose first word is the Item*
constexpr unsigned ItemStack_userData = 0x10; // ItemStackBase: std::unique_ptr<CompoundTag> mUserData
constexpr unsigned ItemStack_netId = 0x80;    // ItemStack: ItemStackNetIdVariant (24 bytes; variant index at +0x10)
constexpr unsigned Container_runtimeId = 0x138; // Container::getContainerRuntimeId() -> uint32_t
constexpr unsigned Player_itemStackNetManager = 0xA38; // seed for VirtualIdentity{0x40, initOpenContainer}
constexpr unsigned ItemStackNetManager_enabled = 0x8;       // bool mIsEnabled
constexpr unsigned ItemStackNetManager_screenStack = 0x38;  // std::deque* mScreenStack (size at +0x28)
constexpr unsigned ItemStackNetManager_currentRequest = 0x60; // std::unique_ptr<ItemStackRequestData>
constexpr unsigned ItemStackNetManager_vtInitOpenContainer = 0x40;
constexpr unsigned ListTag_begin = 0x8;  // std::vector<std::unique_ptr<Tag>> begin
constexpr unsigned ListTag_end = 0x10;   // std::vector<std::unique_ptr<Tag>> end
constexpr unsigned ListTag_type = 0x20;  // uint8_t mType (Tag::Type::Compound == 10)
constexpr uint8_t kCombinedHotbarAndInventoryContainer = 12; // ContainerEnumName::CombinedHotbarAndInventoryContainer (slots 0..35)
// Textured hologram (Android arm64)
constexpr unsigned LevelRenderer_clientInstance = 0x3D8;   // RenderLevel: ldr x22,[x0,#0x3d8]; it is ClientInstance (vtable slot 0x278 / BaseActorRenderContext ctor arg)
constexpr unsigned LevelRenderer_atlasTexture = 0x1B8;     // TexturePtr "atlas.terrain" (written in the LevelRenderer ctor at lib+0xb7936f0)
constexpr unsigned ClientInstance_blockTessellator = 0x628; // game-owned BlockTessellator(nullptr BlockSource), 0x47960 bytes
constexpr unsigned ClientInstance_itemInHandRenderer = 0x650;
constexpr unsigned ItemInHandRenderer_matOpaqueBlock = 0x58;       // MaterialPtr (16 bytes): "opaque_block"
constexpr unsigned ItemInHandRenderer_matOpaqueBlockColor = 0x68;  // "opaque_block_color"
constexpr unsigned ItemInHandRenderer_matAlphaBlock = 0x78;        // "entity_alphatest"
constexpr unsigned ItemInHandRenderer_matBlendBlock = 0x98;        // "entity_alphablend"
constexpr unsigned ItemInHandRenderer_matAlphaColoredBlock = 0xB8; // "item_in_hand_entity_alphatest_color"
constexpr unsigned ItemInHandRenderer_matAlphaOneSidedBlock = 0xD8;        // "entity_alphatest_one_sided"
constexpr unsigned ItemInHandRenderer_matAlphaOneSidedColoredBlock = 0xE8; // "item_in_hand_entity_alphatest_one_sided_color"
constexpr unsigned Mesh_maxSize = 0x270;  // renderMeshImmediately keeps a Mesh in a 0x270-byte frame; reads fields up to +0x250
// Command building (verified identical on 1.26.70.3 and 1.26.71.1)
constexpr unsigned Level_vtGetPrimaryLocalPlayer = 0x270;  // Player* getPrimaryLocalPlayer()
constexpr unsigned PacketSender_vtSendToServer = 0x18;     // void sendToServer(Packet&)
constexpr unsigned CommandOrigin_uuid = 0x8;               // uint64_t[2] mUuid
constexpr unsigned CommandOutput_messages = 0x10;          // std::vector<CommandOutputMessage> (begin, end)
constexpr unsigned CommandOutput_successCount = 0x28;      // int32_t mSuccessCount
constexpr unsigned CommandOutputMessage_size = 0x58;       // stride of CommandOutputMessage
constexpr unsigned CommandOutputMessage_type = 0x0;        // uint32_t (0 = Success, 1 = Error)
constexpr unsigned CommandOutputMessage_id = 0x8;          // std::string mMessageId (libc++ SSO)
constexpr int32_t kCurrentCommandVersion = 57;             // 0x39 on 1.26.70.3 and 1.26.71.1
}  // namespace off

enum Primitive : int { QuadList = 1, LineList = 4 };

using RenderLevelFn = void (*)(void *self, void *screenContext, void *frameRenderObject);
using TessBeginFn = void (*)(void *tess, void *name, int mode, int vertexCount, int buildFaceData);
using TessColorFn = void (*)(void *tess, float r, float g, float b, float a);
using TessVertexFn = void (*)(void *tess, float x, float y, float z);
using RenderMeshFn = void (*)(void *screenContext, void *tess, void *material, char *scratch);

struct BlockPos {
  int x, y, z;
};
struct BlockTypeRef {
  void *blockType;
  uint64_t extra;
};
// The borrowed-string alternative of the game's HashedString. The caller owns the
// characters throughout the synchronous registry lookup.
struct HashedString {
  uint64_t hash = 0;
  const char *text;
  size_t length;
  uint64_t storagePadding = 0;
  uint32_t alternative = 1;
  uint32_t padding = 0;
  const HashedString *lastMatch = nullptr;

  explicit HashedString(std::string_view value) : text(value.data()), length(value.size()) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (unsigned char c : value) h = (h * 0x100000001B3ULL) ^ c;
    hash = value.empty() ? 0 : h;
  }
};
static_assert(offsetof(HashedString, alternative) == 0x20 && sizeof(HashedString) == 0x30);

using BuildBlockFn = bool (*)(void *gameMode, const BlockPos *pos, uint8_t face, uint8_t hand, bool flag);
using UseItemFn = bool (*)(void *gameMode, void *itemStack, uint32_t flag);
using DestroyBlockFn = bool (*)(void *gameMode, const BlockPos *pos, uint8_t face);
using GameModeTickFn = void (*)(void *gameMode);
struct InteractionResult {
  uint64_t a, b;  // passed through untouched; a 16-byte struct keeps both x0 and x1
};
using UseItemOnFn = InteractionResult (*)(void *gameMode, void *itemStack, const BlockPos *pos, uint64_t face,
                                          const void *clickPos, uint64_t slot, const void *block, uint64_t first);
using GetBlockFn = void *(*)(void *blockSource, const BlockPos &pos);
using ItemBlockTypeFn = BlockTypeRef (*)(const void *itemStack);
using SelectSlotFn = bool (*)(void *playerInventory, int slot, uint8_t containerId);
using ItemStackHasItemFn = bool (*)(const void *itemStack);
using ItemStackCopyFn = void *(*)(void *dst, const void *src);
using ItemStackFromBlockFn = void *(*)(void *dst, const void *block, int count, const void *tag);
using ItemStackFromNameFn = void *(*)(void *dst, const char *name, size_t len, int count, int aux, const void *tag);
using ItemStackDefaultCtorFn = void *(*)(void *dst);
using ItemStackBaseLoadFn = void (*)(void *itemStack, const void *compoundTag);
using CompoundTagGetListFn = void *(*)(void *compoundTag, const char *key, size_t len);
struct FullContainerName {
  uint8_t name = 0;
  uint8_t pad0[3]{};
  uint32_t dynamicId = 0;
  uint8_t hasDynamicId = 0;
  uint8_t pad1[3]{};
};
static_assert(sizeof(FullContainerName) == 12);
struct ContainerWeakRef {
  int64_t actorUniqueId = -1;
  int32_t blockPos[3]{};
  uint32_t pad0 = 0;
  uint32_t containerRuntimeId = 0;
  uint32_t pad1 = 0;
  void *weakObj = nullptr;
  void *weakCtrl = nullptr;
};
static_assert(offsetof(ContainerWeakRef, containerRuntimeId) == 0x18 && sizeof(ContainerWeakRef) == 0x30);
struct ItemStackRequestSlotInfo {
  FullContainerName container;
  uint8_t slot = 0;
  uint8_t pad[3]{};
  alignas(8) uint8_t netId[24]{};
};
static_assert(offsetof(ItemStackRequestSlotInfo, slot) == 0x0C &&
              offsetof(ItemStackRequestSlotInfo, netId) == 0x10 &&
              sizeof(ItemStackRequestSlotInfo) == 0x28);
using InitOpenContainerFn = void *(*)(void *netMgr, void *blockSource, const FullContainerName *name,
                                      const ContainerWeakRef *ref);
using BeginRequestFn = void (*)(void *netMgr, uint8_t mode);
using AddRequestActionFn = void (*)(void *netMgr, void **uniqueAction);
using EndRequestFn = void (*)(void *netMgr);
using FlushRequestsFn = void (*)(void *netMgr);
using MakePlaceActionFn = void (*)(void **outUniqueAction, uint8_t amount, const ItemStackRequestSlotInfo *src,
                                   const ItemStackRequestSlotInfo *dst);
using ServerTickFn = uint64_t (*)(void *serverPlayer, void *a1, void *a2, void *a3);
using SetItemFn = void (*)(void *container, int slot, const void *itemStack);
using PlayerGameTypeFn = int (*)(void *player);
using PickBlockFn = void (*)(void *player, const void *hitResult, bool withData);
using HandItemFn = const void *(*)(void *player, uint8_t hand);
using BlockRegistryFn = void *(*)();
using BlockLookupFn = void *(*)(void *registry, const HashedString *name);
using GetHitResultFn = void *(*)(void *level);
// 0x40-byte value the game builds in x8 (hence the user-provided destructor)
struct BlockChangeContext {
  alignas(8) unsigned char raw[0x40];
  ~BlockChangeContext() {}
};
using BlockChangeContextFn = BlockChangeContext (*)(uint32_t sourceId);
using BlockStateByNameFn = void *(*)(const HashedString &name);
using PlacementFn = const void *(*)(void *blockType, void *actor, const BlockPos *pos, uint8_t face, const void *click,
                                    int itemValue);
using SetBlockFn = bool (*)(void *blockSource, const BlockPos *pos, const void *block, int flags, const void *sync,
                            const void *context);

// The game allocates 0x47960 bytes (`mov w0,#0x7960; movk w0,#4,lsl #16` before every ctor call); 0x7960 overflowed the heap.
constexpr size_t kBlockTessellatorSize = 0x47960;
// shared_ptr-like handle; the user-provided destructor makes the ABI return it through x8 like the game does.
// Deliberately never released: materials live for the whole session.
struct MaterialPtr {
  void *ptr = nullptr;
  void *ctrl = nullptr;
  ~MaterialPtr() {}
};
using BlockTessCtorFn = void *(*)(void *self, void *blockSource);
using WorldBlockTessellatorFn = char *(*)(const void *levelRenderer);
using PrepareBlockTessellatorFn = void (*)(void *blockTessellator, const int32_t *origin);
using TessellateInWorldFn = bool (*)(void *blockTessellator, void *tess, const void *block, const int32_t *pos, bool flag);
using BlockRenderLayerFn = uint8_t (*)(const void *block);
using AppendBlockFn = void (*)(void *blockTessellator, void *tess, const void *block);
// Takes a HashedString (hash first, then the name), like block lookups.
using MaterialGetFn = MaterialPtr (*)(void *group, const HashedString &name);

using MeshRenderFn = void (*)(void *mesh, void *context, void *material, uint64_t a3, uint64_t a4, void *textures,
                              void *a6, void *a7);

using CommandPermLevelFn = uint8_t (*)(const void *player);
using LevelHasCommandsFn = bool (*)(const void *level);
using LevelPacketSenderFn = void *(*)(const void *level);
using CommandRequestPacketCtorFn = void *(*)(void *packetBuf, void *payload);
using HandleCommandOutputFn = void (*)(void *commands, const void *origin, const void *output);
using PacketSendToServerFn = void (*)(void *packetSender, void *packet);
using GetPrimaryLocalPlayerFn = void *(*)(const void *level);

}  // namespace bematica::game
