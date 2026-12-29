#include "easyplace.hpp"

#include "game.hpp"
#include "game_identity.hpp"
#include "game_capture.hpp"
#include "hologram.hpp"
#include "itemmap.hpp"
#include "library.hpp"
#include "mesh.hpp"
#include "orient.hpp"

#include "session_log.hpp"
#include <fmt/format.h>
#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <array>
#include <sys/uio.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bematica::easyplace {
namespace {

using namespace game;
using Cell = std::array<int, 3>;

// Given to hook() directly, never through a local: the preloader rewrites it when any mod hooks the same function.
std::atomic<BuildBlockFn> gBuildOrig{nullptr};
std::atomic<UseItemFn> gUseOrig{nullptr};
std::atomic<DestroyBlockFn> gDestroyOrig{nullptr};
std::atomic<GameModeTickFn> gGameModeTickOrig{nullptr};
std::atomic<GameModeTickFn> gSurvivalModeTickOrig{nullptr};
void *gBuildTarget = nullptr, *gUseTarget = nullptr;
void *gDestroyTarget = nullptr, *gGameModeTickTarget = nullptr, *gSurvivalModeTickTarget = nullptr;
constexpr float kReach = 6.0f;  // blocks; how far a tap into the air can reach a ghost block
GetBlockFn gGetBlock = nullptr;
ItemBlockTypeFn gItemBlockType = nullptr;
HandItemFn gHandItem = nullptr;
std::mutex gCaptureMu;
std::function<void(const std::string &)> gCapture;  // set by captureHeldOnce, taken by the next block tap

bool takeCapture(std::function<void(const std::string &)> &out) {
  std::lock_guard lock(gCaptureMu);
  if (!gCapture) return false;
  out = std::move(gCapture);
  gCapture = nullptr;
  return true;
}
SelectSlotFn gSelectSlot = nullptr;
ItemStackHasItemFn gItemStackHasItem = nullptr;
PickBlockFn gPickBlock = nullptr;
PlayerGameTypeFn gGameType = nullptr;
ItemStackCopyFn gItemStackCopy = nullptr;
ItemStackFromBlockFn gItemStackFromBlock = nullptr;
ItemStackFromNameFn gItemStackFromName = nullptr;
InitOpenContainerFn gInitOpenContainer = nullptr;
BeginRequestFn gBeginRequest = nullptr;
AddRequestActionFn gAddAction = nullptr;
EndRequestFn gEndRequest = nullptr;
FlushRequestsFn gFlushRequests = nullptr;
MakePlaceActionFn gMakePlaceAction = nullptr;
ItemStackDefaultCtorFn gItemStackDefaultCtor = nullptr;
ItemStackBaseLoadFn gItemStackBaseLoad = nullptr;
CompoundTagGetListFn gCompoundTagGetList = nullptr;
std::atomic<ServerTickFn> gServerTickOrig{nullptr};
void *gServerTickTarget = nullptr;
BlockRegistryFn gRegistry = nullptr;
BlockLookupFn gLookup = nullptr;
SetBlockFn gSetBlock = nullptr;  // BlockSource::setBlock; only ever called through the vtable slot that points at it
BlockChangeContextFn gMakeCtx = nullptr;
BlockStateByNameFn gStateByName = nullptr;

std::atomic_bool gEnabled{false};
std::atomic_bool gAirPlace{true};
std::atomic_bool gAutoSelect{true};
std::atomic_bool gRestock{false};
std::atomic_bool gRestockShulker{false};
std::atomic_bool gPrinter{false}, gPrinterServers{false};
std::atomic_bool gPrinterHandsFree{false}, gPrinterSkipLiquids{true};
std::atomic_int gPrinterRadius{detail::PrinterConfig::kDefaultRadius};
std::mutex gPrinterMu;
detail::PrinterState gPrinterState;
std::atomic_bool gPasteWanted{false};
std::atomic<int64_t> gServerSeenMs{0};  // last tick of a ServerPlayer in this process: the world is local

int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// Singleplayer (or a world this device hosts) runs its server in-process; on a remote server it never ticks here.
bool localWorld() { return nowMs() - gServerSeenMs.load(std::memory_order_relaxed) < 2000; }
std::function<void(const std::string &)> gMessage;
std::function<void()> gLayerDone;
pl::log::Logger *gLog = nullptr;

// One line per tap, so a tap that "does nothing" can be explained from the log.
// Holding the button repeats placements many times a second, so identical consecutive lines are skipped.
template <typename... Args> void trace(fmt::format_string<Args...> f, Args &&...args) {
  static thread_local std::string last;
  std::string line = fmt::format(f, std::forward<Args>(args)...);
  if (!gLog || line == last) return;
  logMessage(*gLog, 'I', "{}", line);
  last = std::move(line);
}
thread_local bool tInside = false;  // our own calls into buildBlock pass straight through

// Auto-sneak: a click of ours on an interactable support (barrel, chest...) is handled by the server's useItemOn, which
// would open the block. placeAt records the click here; useItemOnDetour makes the player count as sneaking for that one
// call. The server handles it on its own thread after our client call returned, so the record outlives the call.
std::atomic<UseItemOnFn> gUseOnOrig{nullptr};
void *gUseOnTarget = nullptr;
bool hasClientRestockSigs() {
  return gInitOpenContainer && gBeginRequest && gAddAction && gEndRequest && gFlushRequests && gMakePlaceAction;
}
bool hasShulkerRefillSigs() {
  return gItemStackDefaultCtor && gItemStackBaseLoad && gCompoundTagGetList && gItemStackCopy &&
         gServerTickOrig.load(std::memory_order_acquire) != nullptr;
}
detail::Capabilities currentCaps() {
  return detail::capabilities(localWorld(), gPrinter.load(std::memory_order_relaxed),
                              gPrinterServers.load(std::memory_order_relaxed), gUseOnTarget != nullptr,
                              hasClientRestockSigs(), gRestockShulker.load(std::memory_order_relaxed),
                              hasShulkerRefillSigs());
}
detail::PrinterPolicy currentPrinterPolicy() {
  const detail::PrinterConfig cfg{
      .enabled = gPrinter.load(std::memory_order_relaxed),
      .onServers = gPrinterServers.load(std::memory_order_relaxed),
      .handsFree = gPrinterHandsFree.load(std::memory_order_relaxed),
      .radius = gPrinterRadius.load(std::memory_order_relaxed),
      .skipLiquids = gPrinterSkipLiquids.load(std::memory_order_relaxed),
  };
  // Require ServerPlayerTick alongside a GameMode tick hook so hands-free never runs on a ServerPlayer's GameMode.
  const bool hasTickHook = (gGameModeTickOrig.load(std::memory_order_acquire) != nullptr ||
                            gSurvivalModeTickOrig.load(std::memory_order_acquire) != nullptr) &&
                           gServerTickOrig.load(std::memory_order_acquire) != nullptr;
  return detail::printerPolicy(cfg, localWorld(), hasTickHook);
}
bool printerActive() { return currentPrinterPolicy().active; }
std::mutex gSneakMutex;
struct SneakClick {
  bool armed = false;
  BlockPos pos{};
  std::thread::id client;
  std::chrono::steady_clock::time_point at;
} gSneak;

// The player's MoveInputComponent, found the way the game's own sneak check (lib+0x10193c20) finds it.
uint32_t *moveInputOf(void *actor) {
  const char *ctx = static_cast<char *>(actor) + off::Actor_entityContext;
  const char *reg = *reinterpret_cast<char *const *>(ctx + 0x8);
  const uint32_t entity = *reinterpret_cast<const uint32_t *>(ctx + 0x10);
  if (!reg) return nullptr;
  const auto *buckets = *reinterpret_cast<const int64_t *const *>(reg + 0x38);
  const auto *bucketsEnd = *reinterpret_cast<const int64_t *const *>(reg + 0x40);
  const char *entries = *reinterpret_cast<char *const *>(reg + 0x50);
  const char *entriesEnd = *reinterpret_cast<char *const *>(reg + 0x58);
  const auto nBuckets = static_cast<uint32_t>(bucketsEnd - buckets);
  if (!buckets || !nBuckets) return nullptr;
  const int64_t *link = buckets + ((nBuckets - 1) & off::MoveInputComponent_hash);
  const char *e = nullptr;
  for (int guard = 0; guard < 4096; ++guard) {
    if (*link == -1) return nullptr;
    e = entries + *link * 0x20;
    if (*reinterpret_cast<const uint32_t *>(e + 8) == off::MoveInputComponent_hash) break;
    link = reinterpret_cast<const int64_t *>(e);
  }
  if (!e || e == entriesEnd) return nullptr;
  const char *pool = *reinterpret_cast<char *const *>(e + 0x10);
  if (!pool) return nullptr;
  const auto *pages = *reinterpret_cast<const uint32_t *const *const *>(pool + 0x8);
  const auto *pagesEnd = *reinterpret_cast<const uint32_t *const *const *>(pool + 0x10);
  const uint32_t page = (entity >> 11) & 0x7f;
  if (page >= static_cast<uint32_t>(pagesEnd - pages) || !pages[page]) return nullptr;
  const uint32_t slot = pages[page][entity & 0x7ff];
  if ((slot ^ (entity & 0xfffc0000)) >= 0x3ffff) return nullptr;  // entity not in this pool (or stale version)
  char *chunk = (*reinterpret_cast<char *const *const *>(pool + 0x50))[slot >> 7];
  return chunk ? reinterpret_cast<uint32_t *>(chunk + (slot & 0x7f) * off::MoveInputComponent_size) : nullptr;
}

InteractionResult useItemOnDetour(void *gm, void *stack, const BlockPos *pos, uint64_t face, const void *clickPos,
                                  uint64_t slot, const void *block, uint64_t first) {
  UseItemOnFn orig;
  while (!(orig = gUseOnOrig.load(std::memory_order_acquire))) std::this_thread::yield();
  bool sneak = false;
  {
    std::lock_guard lock(gSneakMutex);
    if (gSneak.armed && std::chrono::steady_clock::now() - gSneak.at > std::chrono::seconds(2)) gSneak.armed = false;
    if (gSneak.armed && pos && pos->x == gSneak.pos.x && pos->y == gSneak.pos.y && pos->z == gSneak.pos.z) {
      sneak = true;
      // The client's own prediction runs first on our thread; the server's call is the one that counts.
      if (std::this_thread::get_id() != gSneak.client) gSneak.armed = false;
    }
  }
  void *player = *reinterpret_cast<void **>(static_cast<char *>(gm) + off::GameMode_player);
  uint32_t *input = sneak && player ? moveInputOf(player) : nullptr;
  const uint32_t saved = input ? input[0] : 0;
  if (input) input[0] = saved | 1u;
  const InteractionResult r = orig(gm, stack, pos, face, clickPos, slot, block, first);
  if (input) input[0] = (input[0] & ~1u) | (saved & 1u);
  if (sneak) trace("EasyPlace: auto-sneak on {} {} {} -> {}", pos->x, pos->y, pos->z, input ? "ok" : "unavailable");
  return r;
}

// Bedrock block faces: down, up, north (-z), south (+z), west (-x), east (+x).
constexpr int kFaceDir[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};

// Pointers can carry a hardware tag in the top byte; compare without it.
uintptr_t untag(const void *p) { return reinterpret_cast<uintptr_t>(p) & 0x00FFFFFFFFFFFFFFULL; }

template <typename T> T at(const void *base, unsigned offset) {
  T v;
  std::memcpy(&v, static_cast<const char *>(base) + offset, sizeof(T));
  return v;
}

// Copies memory that may not be mapped: a bad address fails instead of crashing.
bool safeRead(const void *src, void *dst, size_t n) {
  iovec local{dst, n}, remote{reinterpret_cast<void *>(untag(src)), n};
  return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(n);
}

// Class name of a polymorphic game object from its RTTI ("5Level" -> "Level"), or "" if it is not one.
VirtualIdentity gLevel{off::Level_vtGetHitResult}, gDimension{0x28}, gInventory{0x8};
VirtualIdentity gContainer{off::Container_vtSetItem};
VirtualIdentity gNetMgr{off::ItemStackNetManager_vtInitOpenContainer};

VirtualIdentity sourceIdentity() { return {off::BlockSource_vtSetBlock, reinterpret_cast<void *>(gSetBlock)}; }
bool isServerPlayer(const void *player) { return VirtualIdentity{0xC8, gServerTickTarget}.matches(player); }

struct Fields {
  int level = -1, dimension = -1, blockSource = -1, inventory = -1;
  int netMgr = off::Player_itemStackNetManager;
};

void *discover(const VirtualIdentity &identity, const void *owner, int &offset, unsigned from, unsigned to) {
  if (void *p = identity.field(owner, offset)) return p;
  offset = identity.find(owner, from, to);
  return identity.field(owner, offset);
}

thread_local Fields gFields;

void *netMgrOf(void *player) { return discover(gNetMgr, player, gFields.netMgr, 0x800, 0xE00); }

void *sourceOf(void *player) {
  void *dimension = discover(gDimension, player, gFields.dimension, 0x100, 0x400);
  return discover(sourceIdentity(), dimension, gFields.blockSource, 0, 0x400);
}

char *hitResultOf(void *player) {
  void *level = discover(gLevel, player, gFields.level, 0x100, 0x400);
  return level ? static_cast<char *>(reinterpret_cast<GetHitResultFn>(gLevel.function)(level)) : nullptr;
}

// BlockType for a block name. Only touched on the game thread.
const void *blockTypeOf(const std::string &name) {
  static std::unordered_map<std::string, const void *> cache;
  static std::mutex mu;
  std::lock_guard lock(mu);
  if (auto it = cache.find(name); it != cache.end()) return it->second;
  const HashedString hs(name);
  void *block = gLookup(gRegistry(), &hs);
  // The registry lookup hands back the BlockType itself, not a Block.
  const void *type = block;
  cache.emplace(name, type);
  return type;
}

bool isLiquidType(uintptr_t type) {
  static std::array<uintptr_t, 4> liquids{};
  static bool built = false;
  if (!built) {
    built = true;
    static constexpr const char *kNames[4] = {"minecraft:water", "minecraft:flowing_water", "minecraft:lava",
                                              "minecraft:flowing_lava"};
    for (size_t i = 0; i < 4; ++i)
      if (const void *t = blockTypeOf(kNames[i])) liquids[i] = untag(t);
  }
  return type != 0 && std::find(liquids.begin(), liquids.end(), type) != liquids.end();
}

struct World {
  void *blockSource;
  const void *airType;
  uintptr_t blockTypeAt(const Cell &c) const {
    const BlockPos p{c[0], c[1], c[2]};
    void *block = gGetBlock(blockSource, p);
    return block ? untag(at<void *>(block, off::Block_blockType)) : 0;
  }
  bool isAir(const Cell &c) const {
    const uintptr_t t = blockTypeAt(c);
    return t != 0 && t == untag(airType);
  }
  bool isLiquid(const Cell &c) const { return isLiquidType(blockTypeAt(c)); }
  bool isAirOrLiquid(const Cell &c) const {
    const uintptr_t t = blockTypeAt(c);
    return t != 0 && (t == untag(airType) || isLiquidType(t));
  }
};

// Blocks that open, toggle or press when clicked: placing against one would use it instead of placing. Block types are
// looked up by name once (the lists are Bedrock names), so this only runs on the game thread.
bool interactable(const World &w, const Cell &c) {
  static std::unordered_set<uintptr_t> types;
  static bool built = false;
  if (!built) {
    built = true;
    std::vector<std::string> names;
    for (const char *n : {"barrel", "chest", "trapped_chest", "ender_chest", "furnace", "lit_furnace", "blast_furnace",
                          "lit_blast_furnace", "smoker", "lit_smoker", "crafting_table", "hopper", "dropper", "dispenser",
                          "crafter", "brewing_stand", "anvil", "enchanting_table", "lectern", "loom", "cartography_table",
                          "smithing_table", "fletching_table", "grindstone", "stonecutter_block", "beacon", "bell",
                          "jukebox", "noteblock", "cake", "bed", "lever", "stone_button", "polished_blackstone_button",
                          "wooden_button", "wooden_door", "trapdoor", "fence_gate", "unpowered_repeater", "powered_repeater",
                          "unpowered_comparator", "powered_comparator", "daylight_detector", "command_block",
                          "chain_command_block", "repeating_command_block", "chiseled_bookshelf", "decorated_pot",
                          "undyed_shulker_box"})
      names.push_back(std::string("minecraft:") + n);
    for (const char *wood : {"spruce", "birch", "jungle", "acacia", "dark_oak", "mangrove", "cherry", "pale_oak", "bamboo",
                             "crimson", "warped"})
      for (const char *kind : {"door", "trapdoor", "fence_gate", "button"})
        names.push_back(std::string("minecraft:") + wood + "_" + kind);
    for (const char *color : {"white", "orange", "magenta", "light_blue", "yellow", "lime", "pink", "gray", "light_gray",
                              "cyan", "purple", "blue", "brown", "green", "red", "black"})
      names.push_back(std::string("minecraft:") + color + "_shulker_box");
    for (const std::string &n : names)
      if (const void *t = blockTypeOf(n)) types.insert(untag(t));
  }
  const BlockPos p{c[0], c[1], c[2]};
  void *block = gGetBlock(w.blockSource, p);
  return block && types.count(untag(at<void *>(block, off::Block_blockType)));
}

// Spots where the game just refused the block, so the next try goes to another spot instead of the same one again.
// Per thread: only the thread that places uses its own.
constexpr auto kRefusedLife = std::chrono::seconds(2);
thread_local std::map<Cell, std::chrono::steady_clock::time_point> tRefused;

void noteResult(const Cell &c, bool placed) {
  if (!placed) {
    if (tRefused.size() > 256) tRefused.clear();
    tRefused[c] = std::chrono::steady_clock::now() + kRefusedLife;
    return;
  }
  tRefused.erase(c);
  for (const auto &d : kFaceDir) tRefused.erase(Cell{c[0] + d[0], c[1] + d[1], c[2] + d[2]});  // these have a support now
}

// False while the game would refuse `c`: nothing under a block that needs a floor, or it was refused a moment ago.
bool canPlaceNow(const Structure &s, int32_t palette, const World &w, const Cell &c) {
  if (needsFloor(s.palette[palette]) && w.isAirOrLiquid(Cell{c[0], c[1] - 1, c[2]})) return false;
  const auto it = tRefused.find(c);
  return it == tRefused.end() || it->second < std::chrono::steady_clock::now();
}

// The first structure block along the view ray that is still empty in the world, stopping at the block
// that was actually clicked or, with nothing clicked, at reach. Filled cells are skipped: the ray passes
// through plants like grass and flowers, which aren't air.
bool findTarget(const hologram::Snapshot &h, const World &w, const Vec3f &eye, const Vec3f &dir, const Cell *clicked,
                Cell &out) {
  Cell c{static_cast<int>(std::floor(eye.x)), static_cast<int>(std::floor(eye.y)), static_cast<int>(std::floor(eye.z))};
  const float d[3] = {dir.x, dir.y, dir.z}, e[3] = {eye.x, eye.y, eye.z};
  int step[3];
  float tMax[3], tDelta[3];
  for (int a = 0; a < 3; ++a) {
    step[a] = d[a] > 0 ? 1 : -1;
    tDelta[a] = d[a] != 0 ? std::fabs(1.0f / d[a]) : INFINITY;
    const float edge = d[a] > 0 ? c[a] + 1.0f : static_cast<float>(c[a]);
    tMax[a] = d[a] != 0 ? (edge - e[a]) / d[a] : INFINITY;
  }
  const Cell head = c, feet{c[0], c[1] - 1, c[2]};  // the player can't place into their own body
  const SliceFilter filter = makeSliceFilter(*h.structure, h.view);
  float t = 0;  // distance travelled along the ray
  for (int i = 0; i < 64 && t <= kReach + 1; ++i) {
    if (clicked && c == *clicked) return false;
    const int32_t want = c != head && c != feet ? expectedAt(*h.structure, h.origin, h.view, filter, c) : -1;
    if (want >= 0 && w.isAir(c) && canPlaceNow(*h.structure, want, w, c)) {
      out = c;
      return true;
    }
    const int a = tMax[0] < tMax[1] ? (tMax[0] < tMax[2] ? 0 : 2) : (tMax[1] < tMax[2] ? 1 : 2);
    t = tMax[a];
    c[a] += step[a];
    tMax[a] += tDelta[a];
  }
  return false;
}

std::string shortName(const std::string &name) {
  return name.rfind("minecraft:", 0) == 0 ? name.substr(10) : name;
}

void say(const std::string &text) {
  if (gMessage) gMessage(text);
}

// Places the held block into `target` by clicking the face of a solid neighbour. The game checks the
// placement against its current hit result, so that is pointed at the same face for the call.
// `preferFace` (-1: none) is tried first, for blocks whose facing the game takes from the clicked face.
// `airFace`: without a support there, air place may click the empty target cell with that same face.
bool placeAt(void *gm, void *player, const World &w, const Cell &target, uint8_t hand, bool flag, int preferFace = -1,
             bool airFace = false, bool silent = false) {
  // Clicking an interactable block (barrel, door, lever...) uses it instead of placing, so those supports are left out
  // whenever another support or air place can take the click.
  bool otherSupport = gAirPlace.load(std::memory_order_relaxed);
  for (int f = 0; f < 6 && !otherSupport; ++f) {
    const Cell n{target[0] - kFaceDir[f][0], target[1] - kFaceDir[f][1], target[2] - kFaceDir[f][2]};
    otherSupport = !w.isAirOrLiquid(n) && !interactable(w, n);
  }
  // The last pass is air place: click the empty target cell itself, which the game fills since air is
  // replaceable.
  for (int step = 0; step < 8; ++step) {
    if (step == 0 && preferFace < 0) continue;
    // A block whose facing comes from the clicked face (wall sign...) is placed on that face or not at all: any other
    // support would place a different block (a standing sign on top) that the structure does not want.
    if (step > 0 && preferFace >= 0 && !airFace) break;
    if (step > 0 && step < 7 && preferFace >= 0) continue;
    const uint8_t face = static_cast<uint8_t>(step == 0 ? preferFace : step - 1);
    const bool air = face == 6;
    if (air && !gAirPlace.load(std::memory_order_relaxed)) break;
    const uint8_t clickFace = air ? static_cast<uint8_t>(preferFace >= 0 ? preferFace : 1) : face;
    const Cell n = air ? target
                       : Cell{target[0] - kFaceDir[face][0], target[1] - kFaceDir[face][1],
                              target[2] - kFaceDir[face][2]};
    // Clicking a barrel/chest opens it unless the player sneaks; when sneaking it places with the right facing.
    // Auto-sneak patches ServerPlayer's MoveInputComponent in useItemOn, so on remote servers ask the player to sneak.
    const bool useSupport = !air && !w.isAirOrLiquid(n) && interactable(w, n);
    const bool autoSneak = currentCaps().serverAutoSneak;
    if (step == 0 && useSupport && !autoSneak && !silent) say("Sneak while tapping here");
    if (!air && (w.isAirOrLiquid(n) || (otherSupport && step > 0 && interactable(w, n)))) continue;
    const BlockPos pos{n[0], n[1], n[2]};
    if (useSupport && autoSneak) {
      std::lock_guard lock(gSneakMutex);
      gSneak = {true, pos, std::this_thread::get_id(), std::chrono::steady_clock::now()};
    }
    const float hit[3] = {n[0] + 0.5f + 0.5f * kFaceDir[clickFace][0], n[1] + 0.5f + 0.5f * kFaceDir[clickFace][1],
                          n[2] + 0.5f + 0.5f * kFaceDir[clickFace][2]};

    char *hr = hitResultOf(player);

    uint8_t savedHr[0x20];
    float savedAlt[3];
    const bool alt = at<uint8_t>(gm, off::GameMode_hasAltHit) != 0;
    if (hr) {
      std::memcpy(savedHr, hr + off::HitResult_type, sizeof(savedHr));
      const int type = 0, f = clickFace;  // 0 = hit a block
      std::memcpy(hr + off::HitResult_type, &type, 4);
      std::memcpy(hr + off::HitResult_face, &f, 4);
      std::memcpy(hr + off::HitResult_pos, &pos, 12);
      std::memcpy(hr + off::HitResult_hitPos, hit, 12);
    }
    if (alt) {
      std::memcpy(savedAlt, static_cast<char *>(gm) + off::GameMode_altHitPos, sizeof(savedAlt));
      std::memcpy(static_cast<char *>(gm) + off::GameMode_altHitPos, hit, sizeof(hit));
    }

    tInside = true;
    const bool placed = gBuildOrig.load()(gm, &pos, clickFace, hand, flag);
    tInside = false;
    trace("EasyPlace: clicked {} {} {} {} face {} -> {}", air ? "air" : "support", n[0], n[1], n[2], clickFace, placed ? "placed" : "rejected");

    if (hr) std::memcpy(hr + off::HitResult_type, savedHr, sizeof(savedHr));
    if (alt && !placed) std::memcpy(static_cast<char *>(gm) + off::GameMode_altHitPos, savedAlt, sizeof(savedAlt));
    noteResult(target, placed);
    return placed;
  }
  noteResult(target, false);
  if (!silent) say("Nothing to place it against");
  return false;
}

struct Context {
  hologram::Snapshot h;
  void *player = nullptr;
  World world{};
  Vec3f eye{}, dir{};
};


// Everything Easy Place needs about the player and world, or false to leave the tap to the game.
bool contextFail(const char *step) {
  static std::atomic_bool logged{false};
  if (!logged.exchange(true) && gLog) logMessage(*gLog, 'I', "EasyPlace context failed at '{}'", step);
  return false;
}

bool context(void *gm, Context &ctx) {
  ctx.h = hologram::snapshot();
  ctx.player = at<void *>(gm, off::GameMode_player);
  if (!ctx.h.structure) return false;
  if (!ctx.player) return contextFail("player");
  void *source = sourceOf(ctx.player);
  if (!source) return contextFail("dimension or block source");
  const void *air = blockTypeOf("minecraft:air");
  if (!air) return contextFail("air block");
  ctx.world = {source, air};
  // The game's own aim ray (what the crosshair is pointing along), from the current hit result.
  const char *hr = hitResultOf(ctx.player);
  if (!hr) return contextFail("hit result");
  ctx.eye = at<Vec3f>(hr, off::HitResult_rayStart);
  const Vec3f d = at<Vec3f>(hr, off::HitResult_rayDir);
  const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
  if (!(len > 1e-4f) || !std::isfinite(ctx.eye.x)) return contextFail("aim ray");
  ctx.dir = {d.x / len, d.y / len, d.z / len};
  static bool checked = false;  // the player's head is always in air: proves the air test works
  if (!checked) {
    checked = true;
    const Cell head{static_cast<int>(std::floor(ctx.eye.x)), static_cast<int>(std::floor(ctx.eye.y)),
                    static_cast<int>(std::floor(ctx.eye.z))};
    trace("EasyPlace check: head cell {} {} {} air={}", head[0], head[1], head[2], ctx.world.isAir(head));
  }
  return true;
}

// Water and lava come from buckets, which aren't block items: Easy Place leaves those spots to the game.
bool wantsLiquid(const Context &ctx, const Cell &target) {
  const std::string &want = ctx.h.structure->palette[expectedAt(*ctx.h.structure, ctx.h.origin, ctx.h.view, target)].name;
  return want.find("water") != std::string::npos || want.find("lava") != std::string::npos;
}

// The ghost is water or lava from a bucket item: that bucket is auto-picked like a block before the game pours it.
bool wantsBucket(const Context &ctx, const Cell &target) {
  const std::string item =
      itemmap::itemFor(ctx.h.structure->palette[expectedAt(*ctx.h.structure, ctx.h.origin, ctx.h.view, target)].name);
  return item.size() > 7 && item.compare(item.size() - 7, 7, "_bucket") == 0;
}

struct InventoryView {
  void *inventory = nullptr;
  void *container = nullptr;
  using GetItemFn = const void *(*)(void *, int);
  GetItemFn getItem = nullptr;
};

bool inventoryView(void *player, InventoryView &out) {
  out.inventory = discover(gInventory, player, gFields.inventory, 0x100, 0x800);
  if (!out.inventory) return false;
  void *vtable = nullptr, *getItemPtr = nullptr;
  if (!safeRead(static_cast<char *>(out.inventory) + off::PlayerInventory_container, &out.container, 8) ||
      !out.container || !gContainer.matches(out.container) || !safeRead(out.container, &vtable, 8) || !vtable ||
      !safeRead(static_cast<char *>(vtable) + off::Container_vtGetItem, &getItemPtr, 8) || !getItemPtr)
    return false;
  out.getItem = reinterpret_cast<InventoryView::GetItemFn>(getItemPtr);
  return true;
}

const void *itemAt(const InventoryView &view, int slot) { return view.getItem(view.container, slot); }

// The game's own hasItem also demands that the item has a legacy block, which signs, doors, buckets and every other
// component-defined item lack, so a stack of those looked empty. Here a stack has an item when its holder names one.
bool stackHasItem(const void *stack) {
  const void *holder = nullptr, *item = nullptr;
  return stack && gItemStackHasItem && safeRead(static_cast<const char *>(stack) + off::ItemStack_item, &holder, 8) && holder &&
         safeRead(holder, &item, 8) && item;
}

// What places a block: normally its own block item (found by block type); doors, buckets, seeds and the like come from
// an item identified by its full name ("minecraft:spruce_door", "minecraft:oak_sign").
// Comparing by name avoids calling ItemStackFromName on the client tap thread where ItemRegistry TLS may not be bound.
struct Wanted {
  std::string block, itemName;
  const void *type = nullptr;
  uintptr_t key() const {
    return !itemName.empty() ? (static_cast<uintptr_t>(std::hash<std::string>()(itemName)) | uintptr_t{1}) : untag(type);
  }
  const std::string &label() const { return itemName.empty() ? block : itemName; }
};

// ItemStackBase keeps a pointer to a holder whose first word is the Item.
const void *itemOf(const void *stack) {
  const void *holder = nullptr, *item = nullptr;
  if (!stack || !safeRead(static_cast<const char *>(stack) + off::ItemStack_item, &holder, 8) || !holder ||
      !safeRead(holder, &item, 8))
    return nullptr;
  return item;
}

Wanted wantedFor(const std::string &block) { return {block, itemmap::itemFor(block), blockTypeOf(block)}; }

// The client and the in-process server each have their own Item objects, so an Item is compared by its full name.
std::string itemName(const void *item) {
  static std::atomic<int> offset{-1};
  return item ? hologram::nameField(reinterpret_cast<const void *>(untag(item)), offset) : std::string();
}

bool stackMatches(const void *stack, const Wanted &w) {
  if (!stack) return false;
  // An item of the wanted name decides alone: a wall sign's own block item shares its block type but places the wrong thing,
  // and doors/buckets/repeaters have no legacy BlockType on their Item so ItemBlockType returns null for them.
  if (!w.itemName.empty()) return stackHasItem(stack) && itemName(itemOf(stack)) == w.itemName;
  const void *type = gItemBlockType(stack).blockType;
  if (type && w.type && untag(type) == untag(w.type)) return true;
  // Fallback for non-block items whose item name equals the block name (e.g. bed, campfire, hopper, chain).
  return !type && stackHasItem(stack) && !w.block.empty() && itemName(itemOf(stack)) == w.block;
}

// The hotbar slot (0-8) holding `w`, or -1. Reads go through the inventory's own container.
int hotbarSlotWith(void *player, const Wanted &w) {
  InventoryView view;
  if (!inventoryView(player, view)) return -1;
  for (int slot = 0; slot < 9; ++slot)
    if (stackMatches(itemAt(view, slot), w)) return slot;
  return -1;
}

// Switches the held slot to one that holds `w`, as a tap on the hotbar would (the game tells the server).
bool selectFromHotbar(void *player, const Wanted &w) {
  if (!gSelectSlot) return false;
  const int slot = hotbarSlotWith(player, w);
  if (slot < 0) return false;
  InventoryView view;
  if (!inventoryView(player, view)) return false;
  void *inventory = view.inventory;
  const bool ok = gSelectSlot(inventory, slot, 0);
  trace("EasyPlace: auto-select hotbar slot {} -> {}", slot, ok ? "ok" : "rejected");
  return ok;
}

// Moving a stack between inventory slots has to happen on the in-process server's copy of the inventory when the client
// ItemStackRequest path is unavailable, or for own-world shulker box refills. The tap thread posts a job; the server
// thread runs it inside the ServerPlayer's own tick.
struct MoveJob {
  std::atomic_int state{0};  // 0 idle, 1 posted
  Wanted w;
  std::array<uintptr_t, 36> snapshot{};  // Item per slot of the local inventory, for the slots in `check`
  uint64_t check = 0;  // slots the job reads (the move's source): the ServerPlayer must hold the same Item there
  bool inject = false;          // creative-inject: conjure `block` into the hotbar instead of moving a stack
  bool fromShulker = false;     // own-world shulker box refill into an empty hotbar slot
  int preferTarget = -1;        // preferred empty hotbar slot (0..8), or -1
  const void *block = nullptr;  // the wanted type's default Block
  std::chrono::steady_clock::time_point posted{};
};
MoveJob gMove;
std::atomic<uintptr_t> gMoveFailedFor{0};  // type the last move could not do: later taps fall through to pick-block

bool readPtr(const void *at, uintptr_t &out);
void freeTag(uintptr_t tag, uintptr_t tvt);
bool creativeMode(void *player);

uint8_t stackCount(const void *stack) {
  uint8_t count = 0;
  return stackHasItem(stack) && safeRead(static_cast<const char *>(stack) + off::ItemStack_count, &count, 1) && count <= 100
             ? count
             : 0;
}

void destroyItemStack(void *stack) {
  void *vtable = nullptr, *dtor = nullptr;
  if (stack && safeRead(stack, &vtable, 8) && vtable && safeRead(vtable, &dtor, 8) && dtor)
    reinterpret_cast<void (*)(void *)>(dtor)(stack);
}

bool tagIdOf(uintptr_t tag, uint8_t &idOut) {
  uintptr_t tvt = 0, idFn = 0;
  if (!tag || !readPtr(reinterpret_cast<void *>(tag), tvt) || !tvt ||
      !readPtr(reinterpret_cast<void *>(tvt + 0x30), idFn) || !idFn)
    return false;
  idOut = reinterpret_cast<uint8_t (*)(void *)>(idFn)(reinterpret_cast<void *>(tag));
  return true;
}

// Own worlds only, server thread only: moves one matching stack from a shulker box in the player's inventory into
// empty hotbar slot `target`, updating target before removing from the shulker copy so no item can be lost or duplicated.
bool refillFromShulker(const InventoryView &sv, const Wanted &w, int target, SetItemFn setItem) {
  if (!hasShulkerRefillSigs() || !setItem || target < 0 || target >= 9) return false;
  if (stackHasItem(itemAt(sv, target))) return false;  // never overwrite an occupied hotbar slot

  int shulkerSlot = -1;
  int bestEntry = -1;
  int bestCount = 0;

  for (int slot = 0; slot < 36; ++slot) {
    if (slot == target) continue;
    const void *shulker = itemAt(sv, slot);
    if (stackCount(shulker) != 1 || !detail::isShulkerBoxName(itemName(itemOf(shulker)))) continue;
    uintptr_t userData = 0;
    if (!readPtr(static_cast<const char *>(shulker) + off::ItemStack_userData, userData) || !userData) continue;
    void *listTag = gCompoundTagGetList(reinterpret_cast<void *>(userData), "Items", 5);
    uint8_t listId = 0, elemType = 0;
    uintptr_t begin = 0, end = 0;
    if (!listTag || !tagIdOf(untag(listTag), listId) || listId != 9 ||
        !safeRead(static_cast<const char *>(listTag) + off::ListTag_type, &elemType, 1) || elemType != 10 ||
        !readPtr(static_cast<const char *>(listTag) + off::ListTag_begin, begin) ||
        !readPtr(static_cast<const char *>(listTag) + off::ListTag_end, end) ||
        !begin || end <= begin || (end - begin) % 8 != 0)
      continue;
    const size_t n = (end - begin) / 8;
    if (n > 64) continue;  // a shulker box has 27 slots; guard against corrupt pointers

    std::vector<int> counts(n, 0);
    alignas(16) unsigned char probe[off::ItemStack_size + 16];
    for (size_t i = 0; i < n; ++i) {
      uintptr_t entry = 0;
      uint8_t entryId = 0;
      if (!readPtr(reinterpret_cast<void *>(begin + i * 8), entry) || !tagIdOf(entry, entryId) || entryId != 10) continue;
      gItemStackDefaultCtor(probe);
      gItemStackBaseLoad(probe, reinterpret_cast<const void *>(entry));
      if (stackMatches(probe, w)) counts[i] = stackCount(probe);
      destroyItemStack(probe);
    }
    const int idx = detail::pickBestStackIndex(counts);
    if (idx >= 0 && counts[static_cast<size_t>(idx)] > bestCount) {
      bestCount = counts[static_cast<size_t>(idx)];
      bestEntry = idx;
      shulkerSlot = slot;
    }
  }
  if (shulkerSlot < 0 || bestEntry < 0 || bestCount <= 0) return false;

  // Deep-copy the shulker stack (gItemStackCopy clones mUserData) so the live inventory is untouched until verified.
  alignas(16) unsigned char shulkerCopy[off::ItemStack_size + 16];
  alignas(16) unsigned char extracted[off::ItemStack_size + 16];
  gItemStackCopy(shulkerCopy, itemAt(sv, shulkerSlot));
  bool ok = false;
  uintptr_t copyUserData = 0;
  if (readPtr(shulkerCopy + off::ItemStack_userData, copyUserData) && copyUserData) {
    void *listCopy = gCompoundTagGetList(reinterpret_cast<void *>(copyUserData), "Items", 5);
    uint8_t listId = 0, elemType = 0;
    uintptr_t begin = 0, end = 0;
    if (listCopy && tagIdOf(untag(listCopy), listId) && listId == 9 &&
        safeRead(static_cast<const char *>(listCopy) + off::ListTag_type, &elemType, 1) && elemType == 10 &&
        readPtr(static_cast<const char *>(listCopy) + off::ListTag_begin, begin) &&
        readPtr(static_cast<const char *>(listCopy) + off::ListTag_end, end) &&
        begin && end > begin && (end - begin) % 8 == 0) {
      const size_t n = (end - begin) / 8;
      uintptr_t entry = 0;
      uint8_t entryId = 0;
      if (static_cast<size_t>(bestEntry) < n &&
          readPtr(reinterpret_cast<void *>(begin + static_cast<size_t>(bestEntry) * 8), entry) &&
          tagIdOf(entry, entryId) && entryId == 10) {
        gItemStackDefaultCtor(extracted);
        gItemStackBaseLoad(extracted, reinterpret_cast<const void *>(entry));
        const uint8_t extractedCount = stackCount(extracted);
        if (stackMatches(extracted, w) && extractedCount > 0 && !stackHasItem(itemAt(sv, target))) {
          // Remove `bestEntry` from shulkerCopy's ListTag vector and delete the removed CompoundTag via its vtable.
          auto **arr = reinterpret_cast<void **>(begin);
          uintptr_t victimVt = 0;
          readPtr(reinterpret_cast<void *>(entry), victimVt);
          if (static_cast<size_t>(bestEntry + 1) < n)
            std::memmove(arr + bestEntry, arr + bestEntry + 1, (n - static_cast<size_t>(bestEntry) - 1) * sizeof(void *));
          auto **newEnd = arr + (n - 1);
          std::memcpy(static_cast<char *>(listCopy) + off::ListTag_end, &newEnd, sizeof(newEnd));
          freeTag(entry, victimVt);

          // Put the extracted stack into the empty hotbar slot first; only update the shulker once target holds it.
          setItem(sv.container, target, extracted);
          if (stackMatches(itemAt(sv, target), w) && stackCount(itemAt(sv, target)) == extractedCount) {
            setItem(sv.container, shulkerSlot, shulkerCopy);
            trace("EasyPlace: restock {} (x{}) from shulker slot {} -> hotbar slot {} -> ok", shortName(w.label()),
                  extractedCount, shulkerSlot, target);
            ok = true;
          }
        }
        destroyItemStack(extracted);
      }
    }
  }
  destroyItemStack(shulkerCopy);
  return ok;
}

// The client's and the server's copy of a slot must give the same value: the item's name (their Item objects differ, and
// ItemBlockType on an item without a legacy block, like swords or buckets, is not stable between the two).
uintptr_t slotType(const InventoryView &view, int slot) {
  const void *stack = itemAt(view, slot);
  return stackHasItem(stack) ? std::hash<std::string>()(itemName(itemOf(stack))) : 0;
}

// The Inventory's setItem is the resolved InventorySetItem thunk (verified 16-byte ARM64 thunk on 1.26.70.3).
SetItemFn setItemOf(const InventoryView &view) {
  static constexpr uint8_t thunk[16] = {0x08, 0x00, 0x40, 0xF9, 0xE3, 0x03, 0x1F, 0x2A,
                                        0x04, 0x39, 0x40, 0xF9, 0x80, 0x00, 0x1F, 0xD6};
  void *vtable = nullptr, *fn = nullptr;
  if (!safeRead(view.container, &vtable, 8) || !vtable ||
      !safeRead(static_cast<char *>(vtable) + off::Container_vtSetItem, &fn, 8) || !fn)
    return nullptr;
  if (gContainer.function && untag(fn) == untag(gContainer.function)) return reinterpret_cast<SetItemFn>(fn);
  uint8_t code[16];
  if (!safeRead(fn, code, 16) || std::memcmp(code, thunk, 16) != 0) return nullptr;
  return reinterpret_cast<SetItemFn>(fn);
}

void runMoveJob(void *serverPlayer) {
  const auto finish = [&](bool ok) {
    if (!ok) gMoveFailedFor.store(gMove.w.key(), std::memory_order_relaxed);
    else gMoveFailedFor.store(0, std::memory_order_relaxed);
    trace("EasyPlace: auto-pick {} via {} -> {}", shortName(gMove.w.label()),
          gMove.inject ? "creative-inject" : gMove.fromShulker ? "shulker-refill" : "inventory-move",
          ok ? "ok" : "failed");
    gMove.state.store(0, std::memory_order_release);
  };
  InventoryView sv;
  if (!isServerPlayer(serverPlayer) || !inventoryView(serverPlayer, sv)) {  // not ours: wait for the next tick
    if (std::chrono::steady_clock::now() - gMove.posted > std::chrono::seconds(2)) gMove.state.store(0, std::memory_order_release);
    return;
  }
  for (int slot = 0; slot < 36; ++slot)
    if ((gMove.check >> slot & 1) && slotType(sv, slot) != gMove.snapshot[slot]) {
      // Another player's inventory, or ours changed since the tap: a job left posted would block every later auto-pick.
      if (std::chrono::steady_clock::now() - gMove.posted < std::chrono::seconds(1)) return;
      trace("EasyPlace: auto-pick {} -> dropped (slot {}: client item {:#x}, server item {:#x}; source slots {:#x})",
            shortName(gMove.w.label()), slot, gMove.snapshot[slot], slotType(sv, slot), gMove.check);
      gMove.state.store(0, std::memory_order_release);
      return;
    }
  std::array<bool, 9> hotbarOccupied{};
  for (int slot = 0; slot < 9; ++slot) hotbarOccupied[static_cast<size_t>(slot)] = stackHasItem(itemAt(sv, slot));
  int selected = -1;
  safeRead(static_cast<char *>(sv.inventory) + off::PlayerInventory_selectedSlot, &selected, sizeof(selected));
  const bool survival = !creativeMode(serverPlayer);
  int target = -1;
  if (gMove.preferTarget >= 0 && gMove.preferTarget < 9 && !hotbarOccupied[static_cast<size_t>(gMove.preferTarget)])
    target = gMove.preferTarget;
  else
    target = detail::pickRestockSlot(hotbarOccupied, selected, survival || gMove.fromShulker);

  const SetItemFn setItem = setItemOf(sv);
  alignas(16) unsigned char tmp[off::ItemStack_size + 16];
  void *vtable = nullptr, *dtor = nullptr;
  if (gMove.inject) {
    if (target < 0 || !setItem) return finish(false);
    // 0: explicit item name (doors, signs, buckets, repeaters...); 1: block item ctor; 2: block's own name as fallback.
    for (int pass = 0; pass < 3 && !stackMatches(itemAt(sv, target), gMove.w); ++pass) {
      const bool byBlock = pass == 1;
      const std::string &name = pass == 0 ? gMove.w.itemName : gMove.w.block;
      if (pass == 2 && !gMove.w.itemName.empty()) continue;
      if (byBlock ? (!gItemStackFromBlock || !gMove.block) : (name.empty() || !gItemStackFromName)) continue;
      if (byBlock) gItemStackFromBlock(tmp, gMove.block, 1, nullptr);
      else gItemStackFromName(tmp, name.data(), name.size(), 1, 0, nullptr);
      if (!safeRead(tmp, &vtable, 8) || !vtable || !safeRead(vtable, &dtor, 8) || !dtor) return finish(false);  // tmp leaks
      const bool built = stackHasItem(tmp);
      trace("EasyPlace: inject {} by {} -> {}", shortName(gMove.w.label()), byBlock ? "block" : "name",
            built ? "stack has an item" : "empty stack");
      if (built) setItem(sv.container, target, tmp);
      reinterpret_cast<void (*)(void *)>(dtor)(tmp);
    }
    return finish(stackMatches(itemAt(sv, target), gMove.w));
  }
  if (gMove.fromShulker) return finish(refillFromShulker(sv, gMove.w, target, setItem));
  std::vector<int> mainCounts(27, 0);
  for (int slot = 9; slot < 36; ++slot)
    if (stackMatches(itemAt(sv, slot), gMove.w)) mainCounts[static_cast<size_t>(slot - 9)] = stackCount(itemAt(sv, slot));
  const int bestMain = detail::pickBestStackIndex(mainCounts);
  const int source = bestMain >= 0 ? bestMain + 9 : -1;
  if (source < 0 || target < 0 || !setItem || !gItemStackCopy) return finish(false);
  if (survival && stackHasItem(itemAt(sv, target))) return finish(false);  // never overwrite the held item in survival
  gItemStackCopy(tmp, itemAt(sv, target));
  if (!safeRead(tmp, &vtable, 8) || !vtable || !safeRead(vtable, &dtor, 8) || !dtor) return finish(false);  // tmp leaks
  setItem(sv.container, target, itemAt(sv, source));
  setItem(sv.container, source, tmp);
  reinterpret_cast<void (*)(void *)>(dtor)(tmp);
  finish(stackMatches(itemAt(sv, target), gMove.w));
}

// Vanilla placement orients a block by where the player looks. The structure's own states win: once the server has the
// block, the tap thread's job swaps it for the permutation with those states, on the server thread (ServerPlayer tick).
struct OrientJob {
  BlockPos pos;
  uintptr_t type;
  std::string name, desc;                      // desc: the wanted states, for the log
  struct Want {
    std::string key, text;  // text: the value of a string state (isText)
    int value = 0;
    bool isText = false;
  };
  std::vector<Want> want;
  std::string unsupported;  // states of a type that cannot be resolved (lists, floats...)
  int ticks = 0;
  bool verifyOnly = false;  // block entity placed with a chosen face: only log whether the game's own facing matches
};
std::mutex gOrientMu;
std::vector<OrientJob> gOrient;
std::atomic_int gOrientCount{0};
constexpr int kOrientTimeoutTicks = 200;

struct StateDesc {  // value of BlockType's state map: how one state is packed into the permutation index
  uint32_t count, bits, end, mask;
};

bool readPtr(const void *at, uintptr_t &out) {
  if (!safeRead(at, &out, 8)) return false;
  out = untag(reinterpret_cast<void *>(out));
  return true;
}

// BlockType+0x1B0 is the root of a std::map keyed by the BlockState's id (BlockState+8, a small registry index).
bool findStateAt(uintptr_t type, unsigned mapOff, uint64_t key, StateDesc &out) {
  uintptr_t node = 0;
  if (!readPtr(reinterpret_cast<void *>(type + mapOff), node)) return false;
  for (int i = 0; node && i < 64; ++i) {
    uint64_t k = 0;
    if (!safeRead(reinterpret_cast<void *>(node + 0x20), &k, 8)) return false;
    if (k == key) {
      if (!safeRead(reinterpret_cast<void *>(node + 0x28), &out, sizeof(out))) return false;
      const uint32_t shift = out.end + 1 - out.bits;
      return out.count > 0 && out.bits > 0 && out.bits <= 16 && out.end < 16 && out.end + 1 >= out.bits &&
             out.mask == (((1u << out.bits) - 1) << shift);
    }
    if (!readPtr(reinterpret_cast<void *>(node + (k < key ? 8 : 0)), node)) return false;
  }
  return false;
}

// Where Block / BlockType / BlockState keep the fields orientation needs. Seeded with the 1.26.70.3 values and checked
// against oak stairs on the running game so a future game update that shifts them still calibrates cleanly.
struct StateLayout {
  unsigned perms = off::BlockType_permutations, data = off::Block_data, stateMap = off::BlockType_stateMap,
           stateId = off::BlockState_id, stateHash = off::BlockState_hash;
  bool ok = false;
};
StateLayout gLayout;
std::mutex gLayoutMu;
std::atomic_bool gLayoutReady{false};

bool permTable(uintptr_t type, unsigned o, uintptr_t &begin, size_t &count) {
  uintptr_t end = 0;
  if (!readPtr(reinterpret_cast<void *>(type + o), begin) || !readPtr(reinterpret_cast<void *>(type + o + 8), end) ||
      !begin || end <= begin || (end - begin) % 8 || end - begin > 0x10000 * 8)
    return false;
  count = (end - begin) / 8;
  for (size_t i = 0; i < count && i < 4; ++i) {
    uintptr_t e = 0, back = 0;
    if (!readPtr(reinterpret_cast<void *>(begin + i * 8), e) || !e ||
        !readPtr(reinterpret_cast<void *>(e + off::Block_blockType), back) || back != type)
      return false;
  }
  return true;
}

bool findState(uintptr_t type, uint64_t key, StateDesc &out) { return findStateAt(type, gLayout.stateMap, key, out); }

void calibrateLayout() {
  StateLayout &L = gLayout;
  const auto *typeP = blockTypeOf("minecraft:oak_stairs");
  const uintptr_t type = untag(typeP);
  if (!type || !gStateByName) {
    trace("EasyPlace layout: no oak_stairs type or state lookup, keeping defaults");
    return;
  }
  // Permutation table: a vector of Blocks that all point back at the type; stairs have 8.
  uintptr_t begin = 0;
  size_t count = 0;
  if (!permTable(type, L.perms, begin, count) || count < 2) {
    bool found = false;
    for (unsigned o = 0; o < 0x400 && !found; o += 8)
      if (permTable(type, o, begin, count) && count >= 2) L.perms = o, found = true;
    if (!found) return trace("EasyPlace layout: permutation table not found");
  }
  // Each Block knows its own index in that table (a uint16).
  const auto dataOk = [&](unsigned d) {
    for (size_t i = 0; i < count && i < 8; ++i) {
      uintptr_t e = 0;
      uint16_t v = 0xFFFF;
      if (!readPtr(reinterpret_cast<void *>(begin + i * 8), e) || !safeRead(reinterpret_cast<void *>(e + d), &v, 2) || v != i)
        return false;
    }
    return true;
  };
  if (!dataOk(L.data)) {
    bool found = false;
    for (unsigned d = 0; d < 0x300 && !found; d += 2)
      if (dataOk(d)) L.data = d, found = true;
    if (!found) return trace("EasyPlace layout: permutation index in Block not found");
  }
  // BlockState: its name hash, its id, and the type's map from id to bit range.
  const HashedString name("weirdo_direction");
  const uintptr_t st = untag(gStateByName(name));
  if (!st) return trace("EasyPlace layout: weirdo_direction state not found");
  uint64_t h = 0;
  if (!safeRead(reinterpret_cast<void *>(st + L.stateHash), &h, 8) || h != name.hash) {
    bool found = false;
    for (unsigned o = 0; o < 0x80 && !found; o += 8)
      if (safeRead(reinterpret_cast<void *>(st + o), &h, 8) && h == name.hash) L.stateHash = o, found = true;
    if (!found) return trace("EasyPlace layout: BlockState name hash not found");
  }
  const auto stateOk = [&](unsigned idOff, unsigned mapOff) {
    uint64_t id = 0;
    StateDesc d{};
    return safeRead(reinterpret_cast<void *>(st + idOff), &id, 8) && id < 0x10000 && findStateAt(type, mapOff, id, d) &&
           d.count == 4;
  };
  if (!stateOk(L.stateId, L.stateMap)) {
    bool found = false;
    for (unsigned m = 0; m < 0x400 && !found; m += 8)
      for (unsigned i = 0; i < 0x40 && !found; i += 8)
        if (stateOk(i, m)) L.stateId = i, L.stateMap = m, found = true;
    if (!found) return trace("EasyPlace layout: BlockType state map not found");
  }
  L.ok = true;
  gLayoutReady.store(true, std::memory_order_release);
  trace("EasyPlace layout: perms +{:#x} data +{:#x} stateMap +{:#x} stateId +{:#x} stateHash +{:#x}", L.perms, L.data,
        L.stateMap, L.stateId, L.stateHash);
}

const StateLayout &layout() {
  if (gLayoutReady.load(std::memory_order_acquire)) return gLayout;
  std::lock_guard lock(gLayoutMu);
  if (!gLayout.ok && gLookup && gRegistry && gStateByName) calibrateLayout();
  return gLayout;
}

struct TagOut {  // non-trivial destructor: returned through x8 like the game's unique_ptr<Tag>
  void *p = nullptr;
  ~TagOut() {}
};
using StateToTagFn = TagOut (*)(void *state, int value);

// Calls Tag's virtual deleting destructor (Itanium ABI vtable slot +8) after we finish reading it.
void freeTag(uintptr_t tag, uintptr_t tvt) {
  uintptr_t delFn = 0;
  if (tag && tvt && readPtr(reinterpret_cast<void *>(tvt + 8), delFn) && delFn)
    reinterpret_cast<void (*)(void *)>(delFn)(reinterpret_cast<void *>(tag));
}

// BlockState* by name from the game's registry; nullptr when unknown.
void *stateByName(const std::string &key) {
  static std::map<std::string, void *> cache;
  static std::mutex mu;  // the render thread (textured hologram) and the server thread both ask
  std::lock_guard lock(mu);
  if (!gStateByName) return nullptr;
  if (const auto it = cache.find(key); it != cache.end()) return it->second;
  const HashedString name(key);
  uintptr_t st = untag(gStateByName(name));
  uint64_t gotHash = 0;
  if (!st || !safeRead(reinterpret_cast<void *>(st + gLayout.stateHash), &gotHash, 8) || gotHash != name.hash) return nullptr;
  return cache[key] = reinterpret_cast<void *>(st);
}

// Ordinal of a string state's value: BlockState::toTag(ordinal) (vtable slot 0x10) yields a StringTag (id 8, string at +8).
bool stringOrdinal(void *state, uint32_t count, const std::string &text, int &out) {
  static std::map<std::pair<void *, std::string>, int> cache;
  static std::mutex mu;
  std::lock_guard lock(mu);
  if (const auto it = cache.find({state, text}); it != cache.end()) return (out = it->second) >= 0;
  uintptr_t vt = 0, fn = 0;
  if (!readPtr(state, vt) || !vt || !readPtr(reinterpret_cast<void *>(vt + 0x10), fn) || !fn) return false;
  for (uint32_t i = 0; i < count && i < 64; ++i) {
    uintptr_t tag = untag(reinterpret_cast<StateToTagFn>(fn)(state, static_cast<int>(i)).p), tvt = 0, idFn = 0;
    if (!tag || !readPtr(reinterpret_cast<void *>(tag), tvt) || !readPtr(reinterpret_cast<void *>(tvt + 0x30), idFn) || !idFn) {
      freeTag(tag, tvt);
      return false;
    }
    const uint8_t id = reinterpret_cast<uint8_t (*)(void *)>(idFn)(reinterpret_cast<void *>(tag));
    const bool match = id == 8 && *reinterpret_cast<const std::string *>(tag + 8) == text;
    freeTag(tag, tvt);
    if (id != 8) return false;
    if (match) return (cache[{state, text}] = out = static_cast<int>(i)) >= 0;
  }
  cache[{state, text}] = -1;
  return false;
}

// The permutation of `type` that carries the wanted states on top of the states of `block`.
struct Permutation {
  uintptr_t raw = 0;  // the pointer exactly as the type's table holds it, tag byte included
  uint32_t data = 0, index = 0;
  std::string error;  // empty when raw is valid
};

Permutation permutationFor(void *block, uintptr_t type, std::string_view blockName,
                           const std::vector<OrientJob::Want> &wants, const std::string &unsupported) {
  Permutation out;
  const StateLayout &L = layout();
  uint16_t data = 0;
  uintptr_t begin = 0, end = 0;
  if (!safeRead(static_cast<char *>(block) + L.data, &data, 2) ||
      !readPtr(reinterpret_cast<void *>(type + L.perms), begin) ||
      !readPtr(reinterpret_cast<void *>(type + L.perms + 8), end) || end <= begin ||
      end - begin > 0x10000 * 8) {
    out.error = "cannot read the permutation table";
    return out;
  }
  const size_t count = (end - begin) / 8;
  uintptr_t current = 0;
  if (data >= count || !readPtr(reinterpret_cast<void *>(begin + data * 8), current) || current != untag(block)) {
    out.error = fmt::format("permutation table does not hold the block: data {} of {}", data, count);
    return out;
  }

  if (!unsupported.empty()) {
    out.error = "unknown state " + unsupported;
    return out;
  }
  uint32_t index = data;
  size_t applied = 0;
  std::string skipped;
  const auto lookupState = [&](const std::string &key, void *&stateOut, StateDesc &descOut) {
    void *st = stateByName(key);
    uint64_t id = 0;
    if (!st || !safeRead(static_cast<char *>(st) + L.stateId, &id, 8) || !findState(type, id, descOut)) return false;
    stateOut = st;
    return true;
  };
  for (const auto &w : wants) {
    void *state = nullptr;
    StateDesc d{};
    std::string key = w.key;
    orient::StateValue sv{w.value, w.text, w.isText};
    if (!lookupState(key, state, d)) {
      std::string fbKey;
      orient::StateValue fbVal;
      if (orient::legacyFallback(blockName, key, sv, fbKey, fbVal) && lookupState(fbKey, state, d)) {
        key = std::move(fbKey);
        sv = std::move(fbVal);
      } else {
        skipped += (skipped.empty() ? "" : ",") + w.key;
        continue;
      }
    }
    int value = sv.i;
    if (sv.isText && !stringOrdinal(state, d.count, sv.s, value)) {
      out.error = fmt::format("unknown value {}={}", key, sv.s);
      return out;
    }
    if (!orient::packState(index, d.count, d.bits, d.end, d.mask, value)) {
      out.error = fmt::format("{}={} out of range {}", key, value, d.count);
      return out;
    }
    ++applied;
  }
  if (!wants.empty() && applied == 0) {
    out.error = "unknown state " + skipped;
    return out;
  }
  uintptr_t wanted = 0, wantedType = 0;
  if (index >= count || !readPtr(reinterpret_cast<void *>(begin + index * 8), wanted) || !wanted ||
      !readPtr(reinterpret_cast<void *>(wanted + off::Block_blockType), wantedType) || wantedType != type ||
      !safeRead(reinterpret_cast<void *>(begin + index * 8), &out.raw, 8) || untag(reinterpret_cast<void *>(out.raw)) != wanted) {
    out.error = fmt::format("no permutation {} of {}", index, count);
    return out;
  }
  out.data = data;
  out.index = index;
  return out;
}

// Block -> states, the reverse of permutationFor: a Block knows its index in its type's permutation table (L.data), and the
// type's state map says which bits of that index each state owns. Which states a type has is found by looking up each
// candidate name (setStateKeys) in the game's registry and keeping the ones the type's map holds.
std::mutex gKeysMu;
std::vector<std::string> gStateKeys;

struct StateValues {
  int tagId = 0;                  // the game's tag type of the state's values: 1 byte, 2 short, 3 int, 8 string
  std::vector<std::string> text;  // string states: the value of each ordinal
};

// BlockState::toTag(ordinal) gives the value as a Tag whose type id (vtable slot 0x30) says what kind of state it is.
// Cached per state; the tags the game hands out are never freed, like in stringOrdinal.
const StateValues &valuesOf(void *state, uint32_t count) {
  static std::map<void *, StateValues> cache;
  static std::mutex mu;
  std::lock_guard lock(mu);
  if (const auto it = cache.find(state); it != cache.end()) return it->second;
  StateValues &out = cache[state];
  uintptr_t vt = 0, fn = 0;
  if (!readPtr(state, vt) || !vt || !readPtr(reinterpret_cast<void *>(vt + 0x10), fn) || !fn) return out;
  for (uint32_t i = 0; i < count && i < 64; ++i) {
    uintptr_t tag = untag(reinterpret_cast<StateToTagFn>(fn)(state, static_cast<int>(i)).p), tvt = 0, idFn = 0;
    if (!tag || !readPtr(reinterpret_cast<void *>(tag), tvt) || !readPtr(reinterpret_cast<void *>(tvt + 0x30), idFn) || !idFn) {
      freeTag(tag, tvt);
      return out = {};
    }
    const int id = reinterpret_cast<uint8_t (*)(void *)>(idFn)(reinterpret_cast<void *>(tag));
    if (i == 0) out.tagId = id;
    if (id != out.tagId) {
      freeTag(tag, tvt);
      return out = {};
    }
    if (id != 8) {
      freeTag(tag, tvt);
      break;  // numbers: the ordinal is the value
    }
    out.text.push_back(*reinterpret_cast<const std::string *>(tag + 8));
    freeTag(tag, tvt);
  }
  if (out.tagId != 1 && out.tagId != 2 && out.tagId != 3 && out.tagId != 8) out = {};
  return out;
}

struct TypeStates {
  struct One {
    std::string key;
    StateDesc d;
    const StateValues *values;
  };
  std::vector<One> states;
  uint64_t combinations = 1;  // product of the values of every state found
  size_t permutations = 0;    // what the type really has: equal when no state was missed
};

const TypeStates &typeStates(uintptr_t type, const StateLayout &L) {
  static std::map<uintptr_t, TypeStates> cache;
  static std::mutex mu;
  std::lock_guard lock(mu);
  if (const auto it = cache.find(type); it != cache.end()) return it->second;
  TypeStates &out = cache[type];
  uintptr_t begin = 0;
  permTable(type, L.perms, begin, out.permutations);
  std::vector<std::string> keys;
  {
    std::lock_guard keysLock(gKeysMu);
    keys = gStateKeys;
  }
  std::unordered_set<uint64_t> seen;
  for (const std::string &key : keys) {
    void *state = stateByName(key);
    uint64_t id = 0;
    StateDesc d{};
    if (!state || !safeRead(static_cast<char *>(state) + L.stateId, &id, 8) || !findState(type, id, d) || !seen.insert(id).second)
      continue;
    const StateValues &values = valuesOf(state, d.count);
    if (!values.tagId || (values.tagId == 8 && values.text.size() != d.count)) continue;
    out.states.push_back({key, d, &values});
    out.combinations *= d.count;
  }
  return out;
}

const void *defaultBlock(const void *type);

// Blocks with a block entity that are corrected by taking them out and setting them fresh, as paste does, never by swapping
// the block under its entity. Only right after placing, while they are still empty.
bool setFresh(std::string_view name) {
  if (name.starts_with("minecraft:")) name.remove_prefix(10);
  return name.ends_with("_comparator") || name == "hopper" || name == "dropper" || name == "dispenser" || name == "barrel";
}

// 1 done (ok or failed, logged), 0 the server does not have the block yet.
int runOrient(void *serverPlayer, OrientJob &j) {
  void *source = sourceOf(serverPlayer);
  if (!source || !gGetBlock) return 0;
  void *block = gGetBlock(source, j.pos);
  uintptr_t blockType = 0;
  if (!block || !readPtr(static_cast<char *>(block) + off::Block_blockType, blockType) || blockType != j.type) return 0;
  const auto done = [&](const char *status, const std::string &note) {
    if (j.verifyOnly) {
      trace("EasyPlace: native-facing {} {} via face -> {}{}", shortName(j.name), j.desc,
            std::string_view(status) == "ok" ? "ok" : "unchanged", note.empty() ? "" : " (" + note + ")");
      return 1;
    }
    trace("EasyPlace: orient {} {} -> {}{}", shortName(j.name), j.desc, status, note.empty() ? "" : " (" + note + ")");
    return 1;
  };
  const Permutation perm = permutationFor(block, j.type, j.name, j.want, j.unsupported);
  if (!perm.error.empty()) return done("failed", perm.error);
  const uint32_t data = perm.data, index = perm.index;
  if (index == data) return done("ok", "already matches");
  if (j.verifyOnly) return done("unchanged", fmt::format("data {} wanted {}", data, index));
  // The chunk's palette stores Block pointers and finds entries by comparing them whole, tag byte included: setBlock gets
  // the pointer exactly as the game holds it, never the untagged copy used for our own comparisons.
  // Compare tag presence rather than exact top byte so MTE-tagged heap allocations (different 4-bit tags) still pass.
  const uintptr_t wantedRaw = perm.raw;
  if (((wantedRaw >> 56) == 0) != ((reinterpret_cast<uintptr_t>(block) >> 56) == 0))
    return done("failed", "permutation pointer does not carry a tag matching the placed block");

  uintptr_t vtable = 0, slot = 0;
  if (!gSetBlock || !gMakeCtx || !readPtr(source, vtable) || !vtable ||
      !readPtr(reinterpret_cast<void *>(vtable + off::BlockSource_vtSetBlock), slot) ||
      slot != untag(reinterpret_cast<void *>(gSetBlock)))
    return done("failed", "BlockSource::setBlock is not where expected");
  const BlockChangeContext ctx = gMakeCtx(0);
  if (setFresh(j.name)) {
    const void *airType = blockTypeOf("minecraft:air");
    void *air = airType ? const_cast<void *>(defaultBlock(airType)) : nullptr;
    const Permutation empty = air ? permutationFor(air, untag(airType), "minecraft:air", {}, {}) : Permutation{};
    if (!empty.raw || !empty.error.empty()) return done("failed", "no air block");
    const BlockChangeContext clear = gMakeCtx(0);
    reinterpret_cast<SetBlockFn>(slot)(source, &j.pos, reinterpret_cast<void *>(empty.raw), 3, nullptr, &clear);
  }
  const bool set = reinterpret_cast<SetBlockFn>(slot)(source, &j.pos, reinterpret_cast<void *>(wantedRaw), 3, nullptr, &ctx);
  const bool now = reinterpret_cast<uintptr_t>(gGetBlock(source, j.pos)) == wantedRaw;
  return done(set && now ? "ok" : "failed",
              fmt::format("data {} -> {}", data, index));
}

void runOrientJobs(void *serverPlayer) {
  static thread_local bool onServerThread = false;
  if (!onServerThread) {
    if (!isServerPlayer(serverPlayer)) return;
    onServerThread = true;
  }
  std::lock_guard lock(gOrientMu);
  for (size_t i = 0; i < gOrient.size();) {
    OrientJob &j = gOrient[i];
    const bool finished = runOrient(serverPlayer, j) == 1;
    if (!finished && ++j.ticks > kOrientTimeoutTicks)
      trace("EasyPlace: orient {} {} -> failed (the block never appeared)", shortName(j.name), j.desc);
    if (finished || j.ticks > kOrientTimeoutTicks) gOrient.erase(gOrient.begin() + i);
    else ++i;
  }
  gOrientCount.store(static_cast<int>(gOrient.size()), std::memory_order_release);
}

// Player-direction block entities (chest, furnace, barrel...) get their facing from the placing player's yaw, which the
// server reads from the ServerPlayer. The client posts what the structure wants for the spot; the game's own
// getPlacementBlock then returns the permutation with that facing, so the game creates the block entity for the final block.
struct FacingJob {
  BlockPos pos;
  uintptr_t type;
  std::string name, desc;
  std::vector<OrientJob::Want> want;
  std::chrono::steady_clock::time_point expires;
};
std::mutex gFacingMu;
std::vector<FacingJob> gFacing;
std::atomic_int gFacingCount{0}, gFacingHooks{0};  // gFacingHooks: orient::placementHook bits that are installed
constexpr auto kFacingLife = std::chrono::seconds(3);
std::array<std::atomic<PlacementFn>, 3> gPlacementOrig{};
std::array<void *, 3> gPlacementTarget{};

void facingLog(const FacingJob &j, const std::string &status) {
  trace("EasyPlace: native-facing {} {} via server-placement -> {}", shortName(j.name), j.desc, status);
}

// Callers hold gFacingMu.
void expireFacing() {
  const auto now = std::chrono::steady_clock::now();
  for (size_t i = 0; i < gFacing.size();) {
    if (gFacing[i].expires > now) {
      ++i;
      continue;
    }
    facingLog(gFacing[i], "failed(the placement never reached the server)");
    gFacing.erase(gFacing.begin() + i);
  }
  gFacingCount.store(static_cast<int>(gFacing.size()), std::memory_order_release);
}

// Runs on the server thread inside getPlacementBlock; `result` is the block the game picked for the player.
const void *applyFacing(const void *result, void *actor, const BlockPos *pos) {
  if (!result || !pos) return result;
  std::lock_guard lock(gFacingMu);
  expireFacing();
  uintptr_t type = 0;
  if (!readPtr(reinterpret_cast<const char *>(untag(result)) + off::Block_blockType, type)) return result;
  for (size_t i = 0; i < gFacing.size(); ++i) {
    FacingJob &j = gFacing[i];
    if (j.pos.x != pos->x || j.pos.y != pos->y || j.pos.z != pos->z || j.type != type) continue;
    // The client's own prediction runs the same code for the LocalPlayer: leave the job for the server's placement.
    if (!isServerPlayer(actor)) return result;
    const FacingJob job = std::move(j);
    gFacing.erase(gFacing.begin() + i);
    gFacingCount.store(static_cast<int>(gFacing.size()), std::memory_order_release);
    const Permutation perm = permutationFor(const_cast<void *>(result), job.type, job.name, job.want, {});
    if (!perm.error.empty()) {
      facingLog(job, "failed(" + perm.error + ")");
      return result;
    }
    if (perm.index == perm.data) {
      facingLog(job, "passthrough");
      return result;
    }
    if (((perm.raw >> 56) == 0) != ((reinterpret_cast<uintptr_t>(result) >> 56) == 0)) {
      facingLog(job, "failed(permutation pointer does not carry a tag matching the game's block)");
      return result;
    }
    facingLog(job, "ok");
    return reinterpret_cast<const void *>(perm.raw);
  }
  return result;
}

template <size_t N>
const void *placementDetour(void *blockType, void *actor, const BlockPos *pos, uint8_t face, const void *click, int itemValue) {
  PlacementFn orig;
  while (!(orig = gPlacementOrig[N].load(std::memory_order_acquire))) std::this_thread::yield();
  const void *result = orig(blockType, actor, pos, face, click, itemValue);
  return gFacingCount.load(std::memory_order_acquire) > 0 ? applyFacing(result, actor, pos) : result;
}

void runPaste(void *serverPlayer);

uint64_t serverTickDetour(void *self, void *a1, void *a2, void *a3) {
  ServerTickFn orig;
  while (!(orig = gServerTickOrig.load(std::memory_order_acquire))) std::this_thread::yield();
  const uint64_t result = orig(self, a1, a2, a3);
  if (isServerPlayer(self)) {
    gServerSeenMs.store(nowMs(), std::memory_order_relaxed);
    runPaste(self);
  }
  if (gMove.state.load(std::memory_order_acquire) == 1) runMoveJob(self);
  if (gOrientCount.load(std::memory_order_acquire) > 0) runOrientJobs(self);
  return result;
}

// Posts a move of `expected` from the main inventory to the hotbar. True while the move is in flight.
bool queueMove(const InventoryView &view, const Wanted &w, bool survival, int preferTarget = -1) {
  if (!currentCaps().serverInventoryMove) return false;
  if (!gServerTickOrig.load(std::memory_order_acquire) || !gItemStackCopy || !gItemStackHasItem) return false;
  if (gMoveFailedFor.load(std::memory_order_relaxed) == w.key()) return false;
  if (survival) {
    bool hasEmpty = preferTarget >= 0 && preferTarget < 9 && !stackHasItem(itemAt(view, preferTarget));
    for (int slot = 0; slot < 9 && !hasEmpty; ++slot) hasEmpty = !stackHasItem(itemAt(view, slot));
    if (!hasEmpty) return false;
  }
  bool inMain = false;
  for (int slot = 9; slot < 36 && !inMain; ++slot) inMain = stackMatches(itemAt(view, slot), w);
  if (!inMain) return false;
  if (gMove.state.load(std::memory_order_acquire) == 1) return true;
  gMove.w = w;
  gMove.inject = false;
  gMove.fromShulker = false;
  gMove.preferTarget = preferTarget;
  gMove.block = nullptr;
  gMove.check = 0;
  for (int slot = 9; slot < 36; ++slot)
    if (stackMatches(itemAt(view, slot), w)) {
      gMove.snapshot[slot] = slotType(view, slot);
      gMove.check |= uint64_t{1} << slot;
    }
  gMove.posted = std::chrono::steady_clock::now();
  gMove.state.store(1, std::memory_order_release);
  return true;
}

// Own worlds only: posts a server-thread refill from a shulker box in the player's inventory into an empty hotbar slot.
bool queueShulkerRefill(const InventoryView &view, const Wanted &w, int preferTarget = -1) {
  if (!currentCaps().serverShulkerRefill) return false;
  if (!gItemStackHasItem) return false;
  if (gMoveFailedFor.load(std::memory_order_relaxed) == w.key()) return false;
  bool hasEmpty = preferTarget >= 0 && preferTarget < 9 && !stackHasItem(itemAt(view, preferTarget));
  for (int slot = 0; slot < 9 && !hasEmpty; ++slot) hasEmpty = !stackHasItem(itemAt(view, slot));
  if (!hasEmpty) return false;

  uint64_t shulkerMask = 0;
  std::array<uintptr_t, 36> snap{};
  for (int slot = 0; slot < 36; ++slot) {
    if (slot == preferTarget) continue;
    const void *s = itemAt(view, slot);
    uintptr_t userData = 0;
    if (!stackHasItem(s) || !detail::isShulkerBoxName(itemName(itemOf(s))) ||
        !readPtr(static_cast<const char *>(s) + off::ItemStack_userData, userData) || !userData)
      continue;
    snap[slot] = slotType(view, slot);
    shulkerMask |= uint64_t{1} << slot;
  }
  if (shulkerMask == 0) return false;
  if (gMove.state.load(std::memory_order_acquire) == 1) return true;
  gMove.w = w;
  gMove.inject = false;
  gMove.fromShulker = true;
  gMove.preferTarget = preferTarget;
  gMove.block = nullptr;
  gMove.snapshot = snap;
  gMove.check = shulkerMask;
  gMove.posted = std::chrono::steady_clock::now();
  gMove.state.store(1, std::memory_order_release);
  return true;
}

// Normal client-side inventory transfer (works in survival and on remote servers via ItemStackRequestActionPlace).
// Moves the whole stack from main inventory `srcSlot` (9..35) into empty hotbar slot `dstSlot` (0..8).
bool clientTransferSlot(void *player, void *blockSource, const InventoryView &view, int srcSlot, int dstSlot,
                        uintptr_t itemKey) {
  static thread_local detail::RestockTracker tRestock;
  if (!currentCaps().clientRestock || !player || !blockSource) return false;
  if (srcSlot < 9 || srcSlot >= 36 || dstSlot < 0 || dstSlot >= 9) return false;
  const void *src = itemAt(view, srcSlot);
  const void *dst = itemAt(view, dstSlot);
  if (!stackHasItem(src) || stackHasItem(dst)) return false;  // never overwrite an occupied hotbar slot
  const uint8_t count = stackCount(src);
  if (count == 0 || count > 64) return false;
  const int64_t now = nowMs();
  if (tRestock.inFlight(now, itemKey, dstSlot)) return true;

  void *mgr = netMgrOf(player);
  if (!mgr) return false;
  uint8_t enabled = 0;
  void *curReq = nullptr;
  void *screenStack = nullptr;
  size_t screenCount = 0;
  if (!safeRead(static_cast<char *>(mgr) + off::ItemStackNetManager_enabled, &enabled, 1) || !enabled ||
      !safeRead(static_cast<char *>(mgr) + off::ItemStackNetManager_currentRequest, &curReq, 8) || curReq != nullptr ||
      !safeRead(static_cast<char *>(mgr) + off::ItemStackNetManager_screenStack, &screenStack, 8) || !screenStack ||
      !safeRead(static_cast<char *>(screenStack) + 0x28, &screenCount, sizeof(screenCount)) || screenCount == 0)
    return false;

  uint32_t runtimeId = 0;
  if (!safeRead(static_cast<char *>(view.container) + off::Container_runtimeId, &runtimeId, sizeof(runtimeId))) return false;

  FullContainerName combined{};
  combined.name = off::kCombinedHotbarAndInventoryContainer;
  ContainerWeakRef weakRef{};
  weakRef.containerRuntimeId = runtimeId;
  if (!gInitOpenContainer(mgr, blockSource, &combined, &weakRef)) return false;

  ItemStackRequestSlotInfo srcInfo{}, dstInfo{};
  srcInfo.container = combined;
  srcInfo.slot = static_cast<uint8_t>(srcSlot);
  dstInfo.container = combined;
  dstInfo.slot = static_cast<uint8_t>(dstSlot);
  if (!safeRead(static_cast<const char *>(src) + off::ItemStack_netId, srcInfo.netId, sizeof(srcInfo.netId)) ||
      !safeRead(static_cast<const char *>(dst) + off::ItemStack_netId, dstInfo.netId, sizeof(dstInfo.netId)))
    return false;
  int32_t serverId = 0, variantIdx = -1;
  std::memcpy(&serverId, srcInfo.netId, sizeof(serverId));
  std::memcpy(&variantIdx, srcInfo.netId + 0x10, sizeof(variantIdx));
  if (!detail::isValidSourceNetId(variantIdx, serverId)) return false;

  void *action = nullptr;
  gMakePlaceAction(&action, count, &srcInfo, &dstInfo);
  if (!action) return false;
  gBeginRequest(mgr, 0);
  gAddAction(mgr, &action);
  const bool accepted = action == nullptr;
  if (!accepted) {
    uintptr_t avt = 0;
    if (readPtr(action, avt)) freeTag(reinterpret_cast<uintptr_t>(action), avt);
  }
  gEndRequest(mgr);
  if (!accepted) return false;
  gFlushRequests(mgr);
  tRestock.record(now, itemKey, srcSlot, dstSlot);
  trace("EasyPlace: client restock slot {} (x{}) -> hotbar slot {}", srcSlot, count, dstSlot);
  return true;
}

enum class RestockResult { None, InFlight, FullHotbar };

// Brings a matching stack from main inventory (client ItemStackRequest first, then local server fallback) or,
// in own worlds when enabled, from a shulker box into an empty hotbar slot. Never overwrites an occupied hotbar slot.
RestockResult tryRestock(void *player, void *blockSource, const Wanted &w, int preferSlot, bool selectTarget) {
  if (!gItemStackHasItem) return RestockResult::None;
  InventoryView view;
  if (!inventoryView(player, view)) return RestockResult::None;
  std::array<bool, 9> hotbarOccupied{};
  for (int slot = 0; slot < 9; ++slot) hotbarOccupied[static_cast<size_t>(slot)] = stackHasItem(itemAt(view, slot));
  int selected = -1;
  safeRead(static_cast<char *>(view.inventory) + off::PlayerInventory_selectedSlot, &selected, sizeof(selected));
  const int target = preferSlot >= 0 && preferSlot < 9 && !hotbarOccupied[static_cast<size_t>(preferSlot)]
                         ? preferSlot
                         : detail::pickRestockSlot(hotbarOccupied, selected, true);

  std::vector<int> mainCounts(27, 0);
  for (int slot = 9; slot < 36; ++slot)
    if (stackMatches(itemAt(view, slot), w)) mainCounts[static_cast<size_t>(slot - 9)] = stackCount(itemAt(view, slot));
  const int bestMain = detail::pickBestStackIndex(mainCounts);
  if (bestMain >= 0) {
    if (target < 0) return RestockResult::FullHotbar;
    const int srcSlot = bestMain + 9;
    const bool survival = !creativeMode(player);
    if (clientTransferSlot(player, blockSource, view, srcSlot, target, w.key()) ||
        queueMove(view, w, survival, target)) {
      if (selectTarget && gSelectSlot && target != selected) gSelectSlot(view.inventory, target, 0);
      return RestockResult::InFlight;
    }
    return RestockResult::None;
  }

  if (target >= 0 && queueShulkerRefill(view, w, target)) {
    if (selectTarget && gSelectSlot && target != selected) gSelectSlot(view.inventory, target, 0);
    return RestockResult::InFlight;
  }
  return RestockResult::None;
}

struct HeldBefore {
  bool valid = false;
  int slot = -1;
  Wanted wanted;
};

HeldBefore captureHeldBefore(void *player, uint8_t hand) {
  HeldBefore hb;
  if (hand != 0 || !player || !gHandItem || !gItemStackHasItem || !gItemBlockType) return hb;
  if (creativeMode(player)) return hb;
  InventoryView view;
  if (!inventoryView(player, view)) return hb;
  int selected = -1;
  if (!safeRead(static_cast<char *>(view.inventory) + off::PlayerInventory_selectedSlot, &selected, sizeof(selected)) ||
      selected < 0 || selected >= 9)
    return hb;
  const void *stack = itemAt(view, selected);
  if (stackCount(stack) == 0) return hb;
  const std::string name = itemName(itemOf(stack));
  if (name.empty()) return hb;
  hb.valid = true;
  hb.slot = selected;
  hb.wanted.itemName = name;
  hb.wanted.block = name;
  hb.wanted.type = gItemBlockType(stack).blockType;
  return hb;
}

void maybeRestockAfterPlace(void *player, void *blockSource, const HeldBefore &before) {
  if (!before.valid || !gRestock.load(std::memory_order_relaxed)) return;
  InventoryView view;
  if (!inventoryView(player, view)) return;
  if (stackHasItem(itemAt(view, before.slot))) return;  // stack did not run out yet
  if (tryRestock(player, blockSource, before.wanted, before.slot, false) == RestockResult::InFlight)
    trace("EasyPlace: restocking {} into hotbar slot {}", shortName(before.wanted.label()), before.slot);
}

// The default state of a block type: check the known 1.26.70 offset first, falling back to a scan.
const void *defaultBlock(const void *type) {
  auto checkAt = [&](unsigned o) -> const void * {
    const void *p = nullptr, *back = nullptr;
    if (!safeRead(static_cast<const char *>(type) + o, &p, 8) || !p) return nullptr;
    if (!safeRead(static_cast<const char *>(p) + off::Block_blockType, &back, 8)) return nullptr;
    return untag(back) == untag(type) ? p : nullptr;
  };
  if (const void *p = checkAt(off::BlockType_defaultState)) return p;
  for (unsigned o = 0; o < 0x400; o += 8)
    if (const void *p = checkAt(o)) return p;
  return nullptr;
}

// Creative only: posts a job that builds a stack of the wanted block straight into the hotbar. True while in flight.
bool queueInject(const InventoryView &view, const Wanted &w) {
  if (!currentCaps().serverCreativeInject) return false;
  const bool byName = !w.itemName.empty() && gItemStackFromName;
  if (!gServerTickOrig.load(std::memory_order_acquire) || !(gItemStackFromBlock || byName) || !gItemStackHasItem) return false;
  if (gMoveFailedFor.load(std::memory_order_relaxed) == w.key()) return false;
  for (int slot = 0; slot < 36; ++slot)
    if (stackMatches(itemAt(view, slot), w)) return false;  // already carried: nothing to conjure
  if (gMove.state.load(std::memory_order_acquire) == 1) return true;
  const void *block = w.type ? defaultBlock(w.type) : nullptr;
  if (!block && !byName) {
    gMoveFailedFor.store(w.key(), std::memory_order_relaxed);
    trace("EasyPlace: auto-pick {} via creative-inject -> failed", shortName(w.label()));
    return false;
  }
  gMove.w = w;
  gMove.inject = true;
  gMove.fromShulker = false;
  gMove.preferTarget = -1;
  gMove.block = block;
  gMove.check = 0;  // nothing is read from the inventory, so there is nothing to compare
  gMove.posted = std::chrono::steady_clock::now();
  gMove.state.store(1, std::memory_order_release);
  return true;
}

bool pickSource(const World &world, const Vec3f &eye, const Wanted &w, BlockPos &out) {
  if (!gGetBlock) return false;
  const Cell center{static_cast<int>(std::floor(eye.x)), static_cast<int>(std::floor(eye.y)),
                    static_cast<int>(std::floor(eye.z))};
  constexpr int radius = 6;
  for (int y = -radius; y <= radius; ++y)
    for (int z = -radius; z <= radius; ++z)
      for (int x = -radius; x <= radius; ++x) {
        if (x * x + y * y + z * z > radius * radius) continue;
        const BlockPos pos{center[0] + x, center[1] + y, center[2] + z};
        void *block = gGetBlock(world.blockSource, pos);
        void *type = nullptr;
        if (!block || !safeRead(static_cast<char *>(block) + off::Block_blockType, &type, 8) ||
            !type || !w.type || untag(type) != untag(w.type))
          continue;
        out = pos;
        return true;
      }
  return false;
}

// Player::getPlayerGameType; anything but creative (including unknown/default) keeps the survival-safe paths.
bool creativeMode(void *player) {
  static std::atomic_int last{-2};
  const int type = gGameType && player ? gGameType(player) : -1;
  if (last.exchange(type) != type)
    trace("EasyPlace: game mode {}", type == 1 ? "creative" : type == 0 ? "survival" : type == 2 ? "adventure" : "unknown");
  return type == 1;
}

bool autoPick(const Context &ctx, const Wanted &w, bool &restocking, bool &hotbarFull) {
  constexpr std::string_view method = "BlockPickRequest";
  const auto failed = [&] {
    trace("EasyPlace: auto-pick {} via {} -> failed", shortName(w.label()), method);
    return false;
  };
  if (!gSelectSlot || !gItemStackHasItem) return failed();
  InventoryView view;
  if (!inventoryView(ctx.player, view)) return failed();
  const bool creative = creativeMode(ctx.player);
  if (creative && queueInject(view, w)) {
    restocking = true;
    return false;  // creative conjures the item; the next tap finds it in the hotbar
  }
  const RestockResult rr = tryRestock(ctx.player, ctx.world.blockSource, w, -1, true);
  if (rr == RestockResult::InFlight) {
    restocking = true;
    return false;
  }
  if (!creative) {
    if (rr == RestockResult::FullHotbar) hotbarFull = true;
    return false;  // survival: no conjuring and never overwrite the held item
  }
  if (!gPickBlock) return failed();

  int empty = -1;
  for (int slot = 0; slot < 9; ++slot)
    if (!stackHasItem(itemAt(view, slot))) {
      empty = slot;
      break;
    }
  int selected = -1;
  if (empty < 0) {
    if (!safeRead(static_cast<char *>(view.inventory) + off::PlayerInventory_selectedSlot, &selected, sizeof(selected)) ||
        selected < 0 || selected >= 9)
      return failed();
    bool inMain = false;
    for (int slot = 9; slot < 36; ++slot)
      if (stackMatches(itemAt(view, slot), w)) {
        inMain = true;
        break;
      }
    // A survival item in the main inventory must be moved only into an empty hotbar slot.
    // With no such slot, the only safe native path is creative pick-block into the selected slot.
    if (inMain) return failed();
  } else {
    selected = empty;
  }

  if (w.itemName.size() > 7 && w.itemName.compare(w.itemName.size() - 7, 7, "_bucket") == 0) return failed();  // no pick-block for liquids
  BlockPos source{};
  if (!pickSource(ctx.world, ctx.eye, w, source)) return failed();
  if (empty >= 0 && !gSelectSlot(view.inventory, empty, 0)) return failed();
  struct PickHit {
    Vec3f rayStart;
    Vec3f rayDir;
    int type;
    int face;
    BlockPos pos;
    Vec3f hitPos;
  } hit{ctx.eye, ctx.dir, 0, 1, source, {static_cast<float>(source.x), static_cast<float>(source.y + 1),
                                          static_cast<float>(source.z)}};
  gPickBlock(ctx.player, &hit, false);
  const bool ok = stackMatches(itemAt(view, selected), w);
  trace("EasyPlace: auto-pick {} via {} -> {}", shortName(w.label()), method, ok ? "ok" : "failed");
  return ok;
}

// The held block must be the one the structure wants at `target`.
bool holdingRight(const Context &ctx, const Cell &target, uint8_t hand, bool silent = false) {
  const std::string &want = ctx.h.structure->palette[expectedAt(*ctx.h.structure, ctx.h.origin, ctx.h.view, target)].name;
  const Wanted w = wantedFor(want);
  if (!w.type) {
    trace("EasyPlace unknown block: '{}'", want);
    if (!silent) say("Unknown block: " + shortName(want));
    return false;
  }
  const void *stack = gHandItem(ctx.player, hand);
  bool restocking = false, hotbarFull = false;
  if (!stackMatches(stack, w) && hand == 0 && gAutoSelect.load(std::memory_order_relaxed) &&
      (selectFromHotbar(ctx.player, w) || autoPick(ctx, w, restocking, hotbarFull)))
    stack = gHandItem(ctx.player, hand);
  if (!stackMatches(stack, w)) {
    if (silent) return false;  // hands-free scans stay quiet
    if (restocking) say("Restocking " + shortName(w.label()));
    else if (hotbarFull) say("Hotbar full: free a slot for " + shortName(w.label()));
    else say("Hold " + shortName(w.label()));
    return false;
  }
  return true;
}

// In single-slice view, tell the UI once every block of the slice exists in the world.
bool afterPlace(const Context &ctx, bool placed) {
  if (!placed || ctx.h.view.layers != View::Layers::Single || !gLayerDone) return placed;
  const Structure &s = *ctx.h.structure;
  const auto size = viewSize(s, ctx.h.view);
  const SliceFilter filter = makeSliceFilter(s, ctx.h.view);
  int x0 = 0, x1 = size[0], y0 = 0, y1 = size[1], z0 = 0, z1 = size[2];
  if (ctx.h.view.sliceBy == View::SliceBy::Y) {
    if (ctx.h.view.layer < 0 || ctx.h.view.layer >= size[1]) return placed;
    y0 = ctx.h.view.layer;
    y1 = y0 + 1;
  } else if (ctx.h.view.sliceBy == View::SliceBy::X) {
    if (ctx.h.view.layer < 0 || ctx.h.view.layer >= size[0]) return placed;
    x0 = ctx.h.view.layer;
    x1 = x0 + 1;
  } else if (ctx.h.view.sliceBy == View::SliceBy::Z) {
    if (ctx.h.view.layer < 0 || ctx.h.view.layer >= size[2]) return placed;
    z0 = ctx.h.view.layer;
    z1 = z0 + 1;
  }
  for (int x = x0; x < x1; ++x)
    for (int y = y0; y < y1; ++y)
      for (int z = z0; z < z1; ++z) {
        const Cell c{ctx.h.origin[0] + x, ctx.h.origin[1] + y, ctx.h.origin[2] + z};
        if (expectedAt(s, ctx.h.origin, ctx.h.view, filter, c) >= 0 && ctx.world.isAir(c)) return placed;
      }
  gLayerDone();
  return placed;
}

// Swapping the permutation of a block-entity block (barrel...) was the only setBlock the device ever ran before the server
// thread crashed saving that chunk (device log 19:46, see the handoff notes), so those blocks keep their vanilla state until
// the cause is confirmed on a device. Flip kOrientBlockEntities to test them.
constexpr bool kOrientBlockEntities = false;
bool hasBlockEntity(const std::string &n) {
  if (kOrientBlockEntities) return false;
  static constexpr std::string_view exact[] = {
      "barrel", "chest", "trapped_chest", "ender_chest", "furnace", "lit_furnace", "blast_furnace", "lit_blast_furnace",
      "smoker", "lit_smoker", "hopper", "dropper", "dispenser", "crafter", "brewing_stand", "lectern", "chiseled_bookshelf",
      "jukebox", "beacon", "enchanting_table", "bed", "command_block", "chain_command_block", "repeating_command_block",
      "decorated_pot", "daylight_detector", "conduit", "bell", "campfire", "soul_campfire", "end_portal", "end_gateway",
      "mob_spawner", "trial_spawner", "vault", "structure_block", "jigsaw", "sculk_sensor", "calibrated_sculk_sensor",
      "sculk_shrieker", "sculk_catalyst", "skull", "cauldron"};  // comparators: see runOrient
  for (const auto e : exact)
    if (n == e) return true;
  for (const std::string_view suffix : {"_sign", "_banner", "shulker_box", "_bed", "_head", "_skull", "_hanging_sign"})
    if (n.size() >= suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0) return true;
  return false;
}

// The face to click at `target` so the game itself gives the block the structure's facing, or -1 (see orient::clickFace).
int nativeFace(const Context &ctx, const Cell &target) {
  const Structure &st = *ctx.h.structure;
  const int32_t idx = expectedAt(st, ctx.h.origin, ctx.h.view, target);
  if (idx < 0) return -1;
  const BlockState &bs = st.palette[idx];
  for (size_t i = 0; i < bs.states.items.size() && i < bs.states.keys.size(); ++i) {
    const nbt::Tag &t = bs.states.items[i];
    if (bs.states.keys[i] != "facing_direction" ||
        (t.type != nbt::Type::Byte && t.type != nbt::Type::Short && t.type != nbt::Type::Int))
      continue;
    orient::StateValue v{static_cast<int>(t.i), {}, false};
    orient::transformState(bs.name, bs.states.keys[i], v, ctx.h.view.rotation, ctx.h.view.mirror);
    return orient::clickFace(bs.name, bs.states.keys[i], v);
  }
  return -1;
}

// A hopper takes its facing from the clicked face even with nothing behind it, unlike a wall sign.
bool faceInAir(const Context &ctx, const Cell &target) {
  const int32_t idx = expectedAt(*ctx.h.structure, ctx.h.origin, ctx.h.view, target);
  return idx >= 0 && ctx.h.structure->palette[idx].name == "minecraft:hopper";
}

// The placement-time facing the structure wants for `cell`, or false when the block is not one the installed placement hooks cover.
bool buildFacing(const Context &ctx, const Cell &cell, FacingJob &out) {
  const Structure &st = *ctx.h.structure;
  const int32_t idx = expectedAt(st, ctx.h.origin, ctx.h.view, cell);
  if (idx < 0) return false;
  const BlockState &bs = st.palette[idx];
  const int hook = orient::placementHook(bs.name);
  if (!hook || !(gFacingHooks.load(std::memory_order_relaxed) & hook) || nativeFace(ctx, cell) >= 0) return false;
  out = {{cell[0], cell[1], cell[2]}, untag(blockTypeOf(bs.name)), bs.name, {}, {}, {}};
  for (size_t i = 0; i < bs.states.items.size() && i < bs.states.keys.size(); ++i) {
    const nbt::Tag &t = bs.states.items[i];
    const std::string &key = bs.states.keys[i];
    // Comparator mode and repeater tick delay are chosen with facing at placement time.
    if (!orient::isDirectionKey(key) && key != "output_subtract_bit" && key != "repeater_delay") continue;
    orient::StateValue v{static_cast<int>(t.i), t.s, t.type == nbt::Type::String};
    if (!v.isText && t.type != nbt::Type::Byte && t.type != nbt::Type::Short && t.type != nbt::Type::Int) continue;
    orient::transformState(bs.name, key, v, ctx.h.view.rotation, ctx.h.view.mirror);
    out.want.push_back({key, v.s, v.i, v.isText});
    out.desc += fmt::format("{}{}={}", out.desc.empty() ? "" : ",", key, v.isText ? v.s : std::to_string(v.i));
  }
  return out.type && !out.want.empty();
}

// Called before the placement is sent, so the server finds the job when it places the block. True if one was posted.
bool postFacing(const Context &ctx, const Cell &cell) {
  if (!currentCaps().serverFacing) return false;
  FacingJob job;
  if (!buildFacing(ctx, cell, job)) return false;
  job.expires = std::chrono::steady_clock::now() + kFacingLife;
  std::lock_guard lock(gFacingMu);
  expireFacing();
  // Replace any earlier pending facing job at the same cell so repeat taps do not leave a stale job to time out.
  std::erase_if(gFacing, [&](const FacingJob &j) {
    return j.pos.x == job.pos.x && j.pos.y == job.pos.y && j.pos.z == job.pos.z;
  });
  if (gFacing.size() >= 64) gFacing.erase(gFacing.begin());
  gFacing.push_back(std::move(job));
  gFacingCount.store(static_cast<int>(gFacing.size()), std::memory_order_release);
  return true;
}

// The game refused the placement: the job must not linger and hit a later block at the same spot.
void dropFacing(const Cell &cell) {
  std::lock_guard lock(gFacingMu);
  std::erase_if(gFacing, [&](const FacingJob &j) { return j.pos.x == cell[0] && j.pos.y == cell[1] && j.pos.z == cell[2]; });
  gFacingCount.store(static_cast<int>(gFacing.size()), std::memory_order_release);
}

// Posts the structure's states for the block just placed at `cell`. Doors are two blocks: the cell above is posted too.
// The structure's states for `bs`, turned with the view, into `job`. True for the upper half of a door.
bool fillWants(const BlockState &bs, const View &view, OrientJob &job) {
  bool upper = false;
  for (size_t i = 0; i < bs.states.items.size() && i < bs.states.keys.size(); ++i) {
    const nbt::Tag &t = bs.states.items[i];
    const std::string &key = bs.states.keys[i];
    if (t.type == nbt::Type::Byte || t.type == nbt::Type::Short || t.type == nbt::Type::Int) {
      orient::StateValue v{static_cast<int>(t.i), {}, false};
      orient::transformState(bs.name, key, v, view.rotation, view.mirror);
      job.want.push_back({key, {}, v.i, false});
      job.desc += fmt::format("{}{}={}", job.desc.empty() ? "" : ",", key, v.i);
      if (key == "upper_block_bit") upper = v.i != 0;
    } else if (t.type == nbt::Type::String) {
      orient::StateValue v{0, t.s, true};
      orient::transformState(bs.name, key, v, view.rotation, view.mirror);
      job.want.push_back({key, v.s, 0, true});
      job.desc += fmt::format("{}{}={}", job.desc.empty() ? "" : ",", key, v.s);
    } else {
      job.unsupported += (job.unsupported.empty() ? "" : ",") + key;
      job.desc += fmt::format("{}{}=?", job.desc.empty() ? "" : ",", key);
    }
  }
  return upper;
}

void queueOrient(const Context &ctx, const Cell &cell, bool upperDone = false) {
  if (!currentCaps().serverOrient) return;
  if (!gSetBlock || !gMakeCtx || !gStateByName || !gServerTickOrig.load(std::memory_order_acquire)) return;
  const Structure &st = *ctx.h.structure;
  const int32_t idx = expectedAt(st, ctx.h.origin, ctx.h.view, cell);
  if (idx < 0) return;
  const BlockState &bs = st.palette[idx];
  if (bs.states.items.empty()) return;
  OrientJob job{{cell[0], cell[1], cell[2]}, 0, bs.name, {}, {}, {}, 0};
  const bool upper = fillWants(bs, ctx.h.view, job);
  if (setFresh(bs.name)) {
    // Placed in the air a hopper ignores the clicked face, and now and then the placement hook is not asked.
    if (hasBlockEntity(shortName(bs.name))) {
      std::erase_if(job.want, [](const OrientJob::Want &w) { return w.key != "facing_direction"; });
      job.desc = fmt::format("facing_direction={}", job.want.empty() ? 0 : job.want[0].value);
    }
  } else if (hasBlockEntity(shortName(bs.name))) {
    if (nativeFace(ctx, cell) < 0) {
      FacingJob facing;
      if (buildFacing(ctx, cell, facing)) return;  // chosen at placement time; the placement hook logs the result
      trace("EasyPlace: orient {} {} -> skipped (block entity)", shortName(bs.name), job.desc);
      return;
    }
    // The placement clicked the face that makes the game pick this facing; only check, never setBlock.
    job.verifyOnly = true;
    std::erase_if(job.want, [](const OrientJob::Want &w) { return w.key != "facing_direction"; });
    job.desc = fmt::format("facing_direction={}", job.want.empty() ? 0 : job.want[0].value);
  }
  job.type = untag(blockTypeOf(bs.name));
  if (!job.type) return;
  {
    std::lock_guard lock(gOrientMu);
    if (gOrient.size() >= 64) gOrient.erase(gOrient.begin());
    gOrient.push_back(std::move(job));
    gOrientCount.store(static_cast<int>(gOrient.size()), std::memory_order_release);
  }
  if (!upperDone && !upper && bs.name.size() > 5 && bs.name.compare(bs.name.size() - 5, 5, "_door") == 0) {
    const Cell above{cell[0], cell[1] + 1, cell[2]};
    const int32_t a = expectedAt(st, ctx.h.origin, ctx.h.view, above);
    if (a >= 0 && st.palette[a].name == bs.name) queueOrient(ctx, above, true);
  }
}


// Paste: the whole shown structure set straight into the world by the in-process server, like /setblock for every
// block. Only a local world has that server, and only creative mode may use it. Spread over ticks so the game keeps up.
struct Paste {
  hologram::Snapshot h;
  std::array<int, 3> size{};
  int64_t next = 0, total = 0;
  int set = 0, same = 0, failed = 0, stateErrors = 0;
  bool active = false;
};
Paste gPaste;                  // server thread only
detail::PasteRecheck gPasteRecheck;  // server thread only: post-sync client progress recheck
constexpr int kPastePerTick = 512;          // blocks
constexpr int kPasteCellsPerTick = 100000;  // cells looked at: most of a big box is air, which costs next to nothing

void pasteOne(void *source, const Cell &cell) {
  const int32_t idx = expectedAt(*gPaste.h.structure, gPaste.h.origin, gPaste.h.view, cell);
  if (idx < 0) return;
  const BlockState &bs = gPaste.h.structure->palette[idx];
  const void *type = blockTypeOf(bs.name);
  void *base = type ? const_cast<void *>(defaultBlock(type)) : nullptr;
  if (!base) {
    ++gPaste.failed;
    return;
  }
  // The pointer as the type's permutation table holds it (tag byte included), which is what the chunk palette compares.
  uintptr_t raw = reinterpret_cast<uintptr_t>(base);
  OrientJob job{};
  fillWants(bs, gPaste.h.view, job);
  if (const Permutation perm = permutationFor(base, untag(type), bs.name, job.want, job.unsupported); perm.error.empty()) {
    raw = perm.raw;
  } else {
    if (++gPaste.stateErrors <= 20)
      trace("EasyPlace paste: {} {} -> default state ({})", shortName(bs.name), job.desc, perm.error);
    if (const Permutation plain = permutationFor(base, untag(type), bs.name, {}, {}); plain.error.empty()) raw = plain.raw;
  }
  const BlockPos pos{cell[0], cell[1], cell[2]};
  if (reinterpret_cast<uintptr_t>(gGetBlock(source, pos)) == raw) {
    ++gPaste.same;
    gPasteRecheck.record(packWorld(cell[0], cell[1], cell[2]));
    return;
  }
  uintptr_t vtable = 0, slot = 0;
  if (!readPtr(source, vtable) || !vtable || !readPtr(reinterpret_cast<void *>(vtable + off::BlockSource_vtSetBlock), slot) ||
      slot != untag(reinterpret_cast<void *>(gSetBlock))) {
    ++gPaste.failed;
    return;
  }
  const BlockChangeContext ctx = gMakeCtx(0);
  if (reinterpret_cast<SetBlockFn>(slot)(source, &pos, reinterpret_cast<void *>(raw), 3, nullptr, &ctx)) {
    ++gPaste.set;
    // Defer checkPlaced until after paste + server->client sync so the client BlockSource sees the new block
    // instead of racing air (and without triggering per-frame full mesh rebuilds during paste).
    gPasteRecheck.record(packWorld(cell[0], cell[1], cell[2]));
  } else {
    ++gPaste.failed;
  }
}

void runPaste(void *serverPlayer) {
  if (gPasteWanted.exchange(false, std::memory_order_acq_rel)) {
    if (gPaste.active) return say("Paste already running");
    if (!gSetBlock || !gMakeCtx || !gGetBlock) return say("Paste is not available on this game version");
    if (!creativeMode(serverPlayer)) return say("Paste needs creative mode");
    gPaste = {};
    gPaste.h = hologram::snapshot();
    if (!gPaste.h.structure) return say("Load a structure first");
    gPaste.size = viewSize(*gPaste.h.structure, gPaste.h.view);
    gPaste.total = static_cast<int64_t>(gPaste.size[0]) * gPaste.size[1] * gPaste.size[2];
    gPaste.active = true;
    gPasteRecheck.start(gPaste.h.structure.get(), gPaste.h.origin, gPaste.h.view);
    trace("EasyPlace: paste {} cells at {} {} {}", gPaste.total, gPaste.h.origin[0], gPaste.h.origin[1], gPaste.h.origin[2]);
    say("Pasting...");
  }
  if (!gPaste.active) {
    if (gPasteRecheck.active()) {
      const hologram::Snapshot snap = hologram::snapshot();
      const bool same = snap.structure && gPasteRecheck.sameTarget(snap.structure.get(), snap.origin, snap.view);
      gPasteRecheck.tick(
          nowMs(), same, [] { return hologram::placedCells(); },
          [](int x, int y, int z) { hologram::checkPlaced(x, y, z); });
    }
    return;
  }
  void *source = sourceOf(serverPlayer);
  if (!source) return;
  const int64_t sx = gPaste.size[0], sz = gPaste.size[2];
  const SliceFilter pasteFilter = makeSliceFilter(*gPaste.h.structure, gPaste.h.view);
  for (int n = 0, seen = 0; n < kPastePerTick && seen < kPasteCellsPerTick && gPaste.next < gPaste.total; ++seen, ++gPaste.next) {
    // Bottom layer first, so blocks that need support (torches, rails) find it.
    const int64_t i = gPaste.next;
    const Cell c{gPaste.h.origin[0] + static_cast<int>(i % sx), gPaste.h.origin[1] + static_cast<int>(i / (sx * sz)),
                 gPaste.h.origin[2] + static_cast<int>((i / sx) % sz)};
    if (expectedAt(*gPaste.h.structure, gPaste.h.origin, gPaste.h.view, pasteFilter, c) < 0) continue;
    pasteOne(source, c);
    ++n;
  }
  if (gPaste.next < gPaste.total) return;
  gPaste.active = false;
  gPasteRecheck.finishPaste(nowMs());
  trace("EasyPlace: paste done: {} set, {} already right, {} failed, {} without their states", gPaste.set, gPaste.same,
        gPaste.failed, gPaste.stateErrors);
  say(gPaste.failed ? fmt::format("Pasted {} blocks, {} failed (unloaded chunks?)", gPaste.set, gPaste.failed)
                    : fmt::format("Pasted {} blocks", gPaste.set));
  gPaste.h = {};
}

// Printer: fills the nearest ghost blocks in reach whose block the player holds or has in the hotbar, wherever the
// crosshair points. Works when holding the place button, or automatically on client ticks when hands-free is on.
bool printOne(void *gm, const Context &ctx, uint8_t hand, bool flag, bool handsFree = false) {
  const auto pol = currentPrinterPolicy();
  if (!(handsFree ? pol.handsFreeActive : pol.active)) return false;
  const bool local = localWorld();
  const int64_t now = nowMs();
  {
    std::lock_guard lock(gPrinterMu);
    if (!gPrinterState.canPlace(now, handsFree, local, pol.minIntervalMs)) return false;
  }

  const Structure &st = *ctx.h.structure;
  const float reach = pol.reach;
  const int r = static_cast<int>(std::ceil(reach));
  const Cell center{static_cast<int>(std::floor(ctx.eye.x)), static_cast<int>(std::floor(ctx.eye.y)),
                    static_cast<int>(std::floor(ctx.eye.z))};
  const auto size = viewSize(st, ctx.h.view);
  const int minX = std::max(center[0] - r, ctx.h.origin[0]);
  const int maxX = std::min(center[0] + r, ctx.h.origin[0] + size[0] - 1);
  const int minY = std::max(center[1] - r, ctx.h.origin[1]);
  const int maxY = std::min(center[1] + r, ctx.h.origin[1] + size[1] - 1);
  const int minZ = std::max(center[2] - r, ctx.h.origin[2]);
  const int maxZ = std::min(center[2] + r, ctx.h.origin[2] + size[2] - 1);
  if (minX > maxX || minY > maxY || minZ > maxZ) return false;

  const void *held = gHandItem(ctx.player, hand);
  const bool autoSelect = hand == 0 && gAutoSelect.load(std::memory_order_relaxed);
  const SliceFilter filter = makeSliceFilter(st, ctx.h.view);
  std::unordered_map<int32_t, bool> usable;  // palette index -> held or in the hotbar
  std::vector<std::pair<float, Cell>> spots;
  for (int y = minY; y <= maxY; ++y)
    for (int z = minZ; z <= maxZ; ++z)
      for (int x = minX; x <= maxX; ++x) {
        const Cell c{x, y, z};
        const float dx = c[0] + 0.5f - ctx.eye.x, dy = c[1] + 0.5f - ctx.eye.y, dz = c[2] + 0.5f - ctx.eye.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > reach * reach) continue;
        const int32_t idx = expectedAt(st, ctx.h.origin, ctx.h.view, filter, c);
        if (idx < 0) continue;
        auto [it, fresh] = usable.try_emplace(idx, false);
        if (fresh) {
          const Wanted w = wantedFor(st.palette[idx].name);
          it->second = w.type && (stackMatches(held, w) || (autoSelect && hotbarSlotWith(ctx.player, w) >= 0));
        }
        if (!it->second) continue;
        const uintptr_t wt = ctx.world.blockTypeAt(c);
        const bool worldAir = wt != 0 && wt == untag(ctx.world.airType);
        const bool worldLiq = isLiquidType(wt);
        if (!detail::PrinterState::cellReplaceable(worldAir, worldLiq, wantsLiquid(ctx, c), pol.skipLiquids)) continue;
        if (!canPlaceNow(st, idx, ctx.world, c)) continue;
        // The player's own feet and head: a block there would be refused.
        if (c[0] == center[0] && c[2] == center[2] && (c[1] == center[1] || c[1] == center[1] - 1)) continue;
        spots.emplace_back(d2, c);
      }
  std::sort(spots.begin(), spots.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
  for (size_t i = 0; i < spots.size() && i < 4; ++i) {
    const Cell &target = spots[i].second;
    if (!holdingRight(ctx, target, hand, handsFree)) continue;
    const HeldBefore before = gRestock.load(std::memory_order_relaxed) ? captureHeldBefore(ctx.player, hand) : HeldBefore{};
    const bool facing = postFacing(ctx, target);
    const bool placed =
        placeAt(gm, ctx.player, ctx.world, target, hand, flag, nativeFace(ctx, target), faceInAir(ctx, target), handsFree);
    if (placed) {
      {
        std::lock_guard lock(gPrinterMu);
        gPrinterState.notePlaced(now);
      }
      gMoveFailedFor.store(0, std::memory_order_relaxed);
      trace("EasyPlace print: placed at {} {} {}", target[0], target[1], target[2]);
      hologram::checkPlaced(target[0], target[1], target[2]);
      queueOrient(ctx, target);
      maybeRestockAfterPlace(ctx.player, ctx.world.blockSource, before);
      afterPlace(ctx, true);
      return true;
    }
    if (facing) dropFacing(target);
  }
  return false;
}

// Hands-free Printer tick: runs on the local client GameMode/SurvivalMode tick at normal paced speed.
void onGameModeTick(void *gm) {
  if (tInside || !gm) return;
  const auto pol = currentPrinterPolicy();
  if (!pol.handsFreeActive) return;
  const int64_t now = nowMs();
  {
    std::lock_guard lock(gPrinterMu);
    if (!gPrinterState.canScanHandsFree(now, pol.minIntervalMs)) return;
  }
  if (!hologram::inWorld()) return;
  void *player = at<void *>(gm, off::GameMode_player);
  if (!player || isServerPlayer(player)) return;
  {
    std::lock_guard lock(gPrinterMu);
    gPrinterState.noteHandsFreeScan(now);
  }
  Context ctx;
  if (!context(gm, ctx)) return;
  printOne(gm, ctx, 0, false, /*handsFree=*/true);
}

void gameModeTickDetour(void *gm) {
  GameModeTickFn orig;
  while (!(orig = gGameModeTickOrig.load(std::memory_order_acquire))) std::this_thread::yield();
  orig(gm);
  onGameModeTick(gm);
}

void survivalModeTickDetour(void *gm) {
  GameModeTickFn orig;
  while (!(orig = gSurvivalModeTickOrig.load(std::memory_order_acquire))) std::this_thread::yield();
  orig(gm);
  onGameModeTick(gm);
}

// Breaking a block of the build briefly pauses Printer so it does not immediately put the block back.
bool destroyBlockDetour(void *gm, const BlockPos *pos, uint8_t face) {
  DestroyBlockFn orig;
  while (!(orig = gDestroyOrig.load(std::memory_order_acquire))) std::this_thread::yield();
  const bool broken = orig(gm, pos, face);
  if (broken && gm && pos) {
    void *player = at<void *>(gm, off::GameMode_player);
    if (player && !isServerPlayer(player)) {
      const hologram::Snapshot h = hologram::snapshot();
      if (h.structure) {
        const Cell c{pos->x, pos->y, pos->z};
        if (expectedAt(*h.structure, h.origin, h.view, c) >= 0) {
          std::lock_guard lock(gPrinterMu);
          gPrinterState.noteBreak(nowMs(), true);
          trace("EasyPlace print: paused {}ms after breaking build block {} {} {}",
                detail::PrinterConfig::kBreakPauseMs, c[0], c[1], c[2]);
        }
        hologram::checkPlaced(c[0], c[1], c[2]);
      }
    }
  }
  return broken;
}

bool buildBlockInner(void *gm, const BlockPos *pos, uint8_t face, uint8_t hand, bool flag);

// Every placement (vanilla or Easy Place) tells the hologram which spot to recheck, so it never polls the world.
bool buildBlockDetour(void *gm, const BlockPos *pos, uint8_t face, uint8_t hand, bool flag) {
  const bool placed = buildBlockInner(gm, pos, face, hand, flag);
  if (placed && pos && face <= 5) {
    hologram::checkPlaced(pos->x + kFaceDir[face][0], pos->y + kFaceDir[face][1], pos->z + kFaceDir[face][2]);
    hologram::checkPlaced(pos->x, pos->y, pos->z);  // replaceable blocks (grass) are placed into
  }
  return placed;
}

bool buildBlockInner(void *gm, const BlockPos *pos, uint8_t face, uint8_t hand, bool flag) {
  BuildBlockFn orig;
  while (!(orig = gBuildOrig.load(std::memory_order_acquire))) std::this_thread::yield();
  if (tInside) return orig(gm, pos, face, hand, flag);
  if (std::function<void(const std::string &)> capture; gm && takeCapture(capture)) {
    const void *stack = gHandItem(at<void *>(gm, off::GameMode_player), 0);
    capture(stack && stackHasItem(stack) ? itemName(itemOf(stack)) : std::string());
    return false;
  }
  const auto vanillaPlace = [&] {
    void *player = gm ? at<void *>(gm, off::GameMode_player) : nullptr;
    const HeldBefore before =
        hand == 0 && gRestock.load(std::memory_order_relaxed) ? captureHeldBefore(player, hand) : HeldBefore{};
    const bool placed = orig(gm, pos, face, hand, flag);
    if (placed) {
      gMoveFailedFor.store(0, std::memory_order_relaxed);
      if (before.valid) maybeRestockAfterPlace(player, sourceOf(player), before);
    }
    return placed;
  };
  Context ctx;
  const bool printing = printerActive();
  if (!(gEnabled.load(std::memory_order_relaxed) || printing) || !gm || !pos || face > 5 || !context(gm, ctx)) {
    trace("EasyPlace build: pass (enabled={} context={})", gEnabled.load(), gm && pos && face <= 5);
    return vanillaPlace();
  }
  if (printing && printOne(gm, ctx, hand, flag)) return true;
  if (!gEnabled.load(std::memory_order_relaxed)) return vanillaPlace();
  trace("EasyPlace build: clicked {} {} {} face {} cam {:.1f} {:.1f} {:.1f} dir {:.2f} {:.2f} {:.2f}", pos->x, pos->y,
        pos->z, face, ctx.eye.x, ctx.eye.y, ctx.eye.z, ctx.dir.x, ctx.dir.y, ctx.dir.z);

  const Cell clicked{pos->x, pos->y, pos->z};
  const Cell normal{clicked[0] + kFaceDir[face][0], clicked[1] + kFaceDir[face][1], clicked[2] + kFaceDir[face][2]};
  Cell target;
  if (!findTarget(ctx.h, ctx.world, ctx.eye, ctx.dir, &clicked, target)) {
    if (expectedAt(*ctx.h.structure, ctx.h.origin, ctx.h.view, normal) < 0) {
      trace("EasyPlace build: no ghost block on the view ray, vanilla placement");
      return vanillaPlace();
    }
    target = normal;  // aimed straight at a ghost block's spot
  }
  if (wantsLiquid(ctx, target)) {
    if (wantsBucket(ctx, target) && !holdingRight(ctx, target, hand)) {
      trace("EasyPlace build: no bucket in hand for {} {} {}", target[0], target[1], target[2]);
      return false;
    }
    trace("EasyPlace build: liquid wanted at {} {} {}, vanilla placement", target[0], target[1], target[2]);
    return orig(gm, pos, face, hand, flag);
  }
  // Only the fallback (the spot next to the clicked face) can be filled here, e.g. by grass the game will
  // replace; the game decides whether it can place there.
  if (!holdingRight(ctx, target, hand)) {
    trace("EasyPlace build: wrong block in hand for {} {} {}", target[0], target[1], target[2]);
    return false;
  }
  trace("EasyPlace build: placing at {} {} {}", target[0], target[1], target[2]);

  const HeldBefore before = gRestock.load(std::memory_order_relaxed) ? captureHeldBefore(ctx.player, hand) : HeldBefore{};
  const int nativeClick = nativeFace(ctx, target);
  const bool facing = postFacing(ctx, target);
  if (target == normal && (nativeClick < 0 || nativeClick == face)) {
    tInside = true;
    const bool placed = orig(gm, pos, face, hand, flag);
    tInside = false;
    noteResult(target, placed);
    if (placed) {
      gMoveFailedFor.store(0, std::memory_order_relaxed);
      queueOrient(ctx, target);
      maybeRestockAfterPlace(ctx.player, ctx.world.blockSource, before);
    } else if (facing) {
      dropFacing(target);
    }
    return afterPlace(ctx, placed);
  }
  const bool placed = placeAt(gm, ctx.player, ctx.world, target, hand, flag, nativeClick, faceInAir(ctx, target));
  if (placed) {
    gMoveFailedFor.store(0, std::memory_order_relaxed);
    queueOrient(ctx, target);
    maybeRestockAfterPlace(ctx.player, ctx.world.blockSource, before);
  } else if (facing) {
    dropFacing(target);
  }
  return afterPlace(ctx, placed);
}

// Tapping while aiming at air: the game never calls buildBlock, so a ghost block in reach is placed here.
bool useItemDetour(void *gm, void *stack, uint32_t flag) {
  UseItemFn orig;
  while (!(orig = gUseOrig.load(std::memory_order_acquire))) std::this_thread::yield();
  if (tInside) return orig(gm, stack, flag);
  Context ctx;
  const bool printing = printerActive();
  if (!(gEnabled.load(std::memory_order_relaxed) || printing) || !gm || !context(gm, ctx)) {
    trace("EasyPlace air: pass (enabled={})", gEnabled.load());
    return orig(gm, stack, flag);
  }
  if (printing && printOne(gm, ctx, 0, false)) return true;
  if (!gEnabled.load(std::memory_order_relaxed)) return orig(gm, stack, flag);
  Cell target;
  if (!findTarget(ctx.h, ctx.world, ctx.eye, ctx.dir, nullptr, target)) {
    trace("EasyPlace air: no ghost block within reach (cam {:.1f} {:.1f} {:.1f} dir {:.2f} {:.2f} {:.2f})",
          ctx.eye.x, ctx.eye.y, ctx.eye.z, ctx.dir.x, ctx.dir.y, ctx.dir.z);
    return orig(gm, stack, flag);
  }
  if (!ctx.world.isAir(target)) return orig(gm, stack, flag);
  if (wantsLiquid(ctx, target)) {  // the bucket pours where the game aims it; then the ghost is rechecked
    if (wantsBucket(ctx, target) && !holdingRight(ctx, target, 0)) {
      trace("EasyPlace air: no bucket in hand for {} {} {}", target[0], target[1], target[2]);
      return false;
    }
    const void *held = gHandItem(ctx.player, 0);  // auto-select may have switched the slot since `stack` was taken
    const bool used = orig(gm, held ? const_cast<void *>(held) : stack, flag);
    if (used) hologram::checkPlaced(target[0], target[1], target[2]);
    return used;
  }
  if (!holdingRight(ctx, target, 0)) {
    trace("EasyPlace air: wrong block in hand for {} {} {}", target[0], target[1], target[2]);
    return false;
  }
  trace("EasyPlace air: placing at {} {} {}", target[0], target[1], target[2]);
  const HeldBefore before = gRestock.load(std::memory_order_relaxed) ? captureHeldBefore(ctx.player, 0) : HeldBefore{};
  const bool facing = postFacing(ctx, target);
  const bool placed = placeAt(gm, ctx.player, ctx.world, target, 0, false, nativeFace(ctx, target), faceInAir(ctx, target));
  if (placed) {
    gMoveFailedFor.store(0, std::memory_order_relaxed);
    hologram::checkPlaced(target[0], target[1], target[2]);
    queueOrient(ctx, target);
    maybeRestockAfterPlace(ctx.player, ctx.world.blockSource, before);
  } else if (facing) {
    dropFacing(target);
  }
  return afterPlace(ctx, placed);
}

// Optional: without a hook, yaw-driven block entities keep the game's own facing (logged as skipped).
template <size_t N> void hookPlacement(pl::log::Logger &log, const char *name, const char *signature, uintptr_t offset, int bit) {
  const uintptr_t addr = pl::memory::resolveSignature(signature, "libminecraftpe.so");
  if (!addr) {
    logMessage(log, 'W', "BE-Matica: {} not found, native facing of that block family disabled", name);
    return;
  }
  void *target = reinterpret_cast<void *>(addr + offset);
  if (pl::memory::hook(target, reinterpret_cast<void *>(&placementDetour<N>), reinterpret_cast<void **>(&gPlacementOrig[N])) != 0) {
    logMessage(log, 'W', "BE-Matica: could not hook {}, native facing of that block family disabled", name);
    return;
  }
  gPlacementTarget[N] = target;
  gFacingHooks.fetch_or(bit);
  logMessage(log, 'I', "BE-Matica: {} at {:#x}", name, addr + offset);
}

void installFacingHooks(pl::log::Logger &log) {
  if (!gStateByName) return;
  hookPlacement<0>(log, "PlacementBase", sig::PlacementBase, 0, 1);
  hookPlacement<1>(log, "PlacementBarrel", sig::PlacementBarrel, sig::PlacementBarrelOffset, 2);
  hookPlacement<2>(log, "PlacementDispenser", sig::PlacementDispenser, 0, 4);
}

bool install(pl::log::Logger &log, std::string &error) {
  struct Want {
    const char *name, *sig;
    void **out;
  };
  void *build = nullptr, *use = nullptr, *serverTick = nullptr, *useOn = nullptr;
  void *destroyBlock = nullptr, *gmTick = nullptr, *smTick = nullptr;
  const Want wants[] = {
      {"LevelHitResult", sig::LevelHitResult, &gLevel.function},
      {"DimensionIdentity", sig::DimensionIdentity, &gDimension.function},
      {"PlayerInventoryIdentity", sig::PlayerInventoryIdentity, &gInventory.function},
      {"InventorySetItem", sig::InventorySetItem, &gContainer.function},
      {"BuildBlock", sig::BuildBlock, &build},
      {"BaseUseItem", sig::BaseUseItem, &use},
      {"UseItemOn", sig::UseItemOn, &useOn},
      {"DestroyBlock", sig::DestroyBlock, &destroyBlock},
      {"GameModeTick", sig::GameModeTick, &gmTick},
      {"SurvivalModeTick", sig::SurvivalModeTick, &smTick},
      {"BlockSourceGetBlock", sig::BlockSourceGetBlock, reinterpret_cast<void **>(&gGetBlock)},
      {"ItemBlockType", sig::ItemBlockType, reinterpret_cast<void **>(&gItemBlockType)},
      {"SelectSlot", sig::SelectSlot, reinterpret_cast<void **>(&gSelectSlot)},
      {"ItemStackHasItem", sig::ItemStackHasItem, reinterpret_cast<void **>(&gItemStackHasItem)},
      {"PlayerGameType", sig::PlayerGameType, reinterpret_cast<void **>(&gGameType)},
      {"PickBlock", sig::PickBlock, reinterpret_cast<void **>(&gPickBlock)},
      {"ItemStackCopy", sig::ItemStackCopy, reinterpret_cast<void **>(&gItemStackCopy)},
      {"ItemStackFromBlock", sig::ItemStackFromBlock, reinterpret_cast<void **>(&gItemStackFromBlock)},
      {"ItemStackFromName", sig::ItemStackFromName, reinterpret_cast<void **>(&gItemStackFromName)},
      {"ItemStackNetManagerInitOpenContainer", sig::ItemStackNetManagerInitOpenContainer,
       reinterpret_cast<void **>(&gInitOpenContainer)},
      {"ItemStackNetManagerBeginRequest", sig::ItemStackNetManagerBeginRequest,
       reinterpret_cast<void **>(&gBeginRequest)},
      {"ItemStackNetManagerAddAction", sig::ItemStackNetManagerAddAction, reinterpret_cast<void **>(&gAddAction)},
      {"ItemStackNetManagerEndRequest", sig::ItemStackNetManagerEndRequest, reinterpret_cast<void **>(&gEndRequest)},
      {"ItemStackNetManagerFlush", sig::ItemStackNetManagerFlush, reinterpret_cast<void **>(&gFlushRequests)},
      {"MakePlaceAction", sig::MakePlaceAction, reinterpret_cast<void **>(&gMakePlaceAction)},
      {"ItemStackDefaultCtor", sig::ItemStackDefaultCtor, reinterpret_cast<void **>(&gItemStackDefaultCtor)},
      {"ItemStackBaseLoad", sig::ItemStackBaseLoad, reinterpret_cast<void **>(&gItemStackBaseLoad)},
      {"CompoundTagGetList", sig::CompoundTagGetList, reinterpret_cast<void **>(&gCompoundTagGetList)},
      {"ServerPlayerTick", sig::ServerPlayerTick, &serverTick},
      {"HandItem", sig::HandItem, reinterpret_cast<void **>(&gHandItem)},
      {"BlockRegistry", sig::BlockRegistry, reinterpret_cast<void **>(&gRegistry)},
      {"BlockLookupByName", sig::BlockLookupByName, reinterpret_cast<void **>(&gLookup)},
      {"BlockSourceSetBlock", sig::BlockSourceSetBlock, reinterpret_cast<void **>(&gSetBlock)},
      {"BlockChangeContext", sig::BlockChangeContext, reinterpret_cast<void **>(&gMakeCtx)},
      {"BlockStateByName", sig::BlockStateByName, reinterpret_cast<void **>(&gStateByName)},
  };
  // Per-signature resolution avoids receiving a preloader-owned STL container across the DSO boundary.
  std::unordered_map<std::string, uintptr_t> found;
  found.reserve(std::size(wants));
  for (const auto &w : wants) found[w.sig] = pl::memory::resolveSignature(w.sig, "libminecraftpe.so");
  // Another mod that loaded first may have hooked one of our functions: its jump replaced the first 16 bytes. Look again
  // without them (the rest still matches once on 26.60) and hook on top of it.
  for (void **hooked : {&build, &use, &serverTick, &useOn, &destroyBlock, &gmTick, &smTick}) {
    const Want &w = *std::find_if(std::begin(wants), std::end(wants), [&](const Want &x) { return x.out == hooked; });
    if (found[w.sig]) continue;
    std::string masked;
    size_t token = 0;
    for (std::string_view rest = w.sig; !rest.empty(); ++token) {
      const size_t space = rest.find(' ');
      masked += (token ? " " : "") + std::string(token < 16 ? "?" : rest.substr(0, space));
      rest = space == std::string_view::npos ? std::string_view{} : rest.substr(space + 1);
    }
    if (const uintptr_t addr = pl::memory::resolveSignature(masked, "libminecraftpe.so")) {
      found[w.sig] = addr;
      logMessage(log, 'I', "BE-Matica: {} was already hooked by another mod, hooking on top of it", w.name);
    }
  }
  for (const auto &w : wants) {
    const auto it = found.find(w.sig);
    const bool restockSig = w.out == reinterpret_cast<void **>(&gInitOpenContainer) ||
                            w.out == reinterpret_cast<void **>(&gBeginRequest) ||
                            w.out == reinterpret_cast<void **>(&gAddAction) ||
                            w.out == reinterpret_cast<void **>(&gEndRequest) ||
                            w.out == reinterpret_cast<void **>(&gFlushRequests) ||
                            w.out == reinterpret_cast<void **>(&gMakePlaceAction);
    const bool shulkerSig = w.out == reinterpret_cast<void **>(&gItemStackDefaultCtor) ||
                            w.out == reinterpret_cast<void **>(&gItemStackBaseLoad) ||
                            w.out == reinterpret_cast<void **>(&gCompoundTagGetList);
    const bool optional = w.out == reinterpret_cast<void **>(&gSelectSlot) ||
                          w.out == reinterpret_cast<void **>(&gItemStackHasItem) ||
                          w.out == reinterpret_cast<void **>(&gPickBlock) ||
                          w.out == reinterpret_cast<void **>(&gGameType) ||
                          w.out == reinterpret_cast<void **>(&gItemStackCopy) ||
                          w.out == reinterpret_cast<void **>(&gItemStackFromBlock) ||
                          w.out == reinterpret_cast<void **>(&gItemStackFromName) || w.out == &serverTick || w.out == &useOn ||
                          w.out == &destroyBlock || w.out == &gmTick || w.out == &smTick ||
                          w.out == reinterpret_cast<void **>(&gSetBlock) || w.out == reinterpret_cast<void **>(&gMakeCtx) ||
                          w.out == reinterpret_cast<void **>(&gStateByName) || restockSig || shulkerSig;
    if ((it == found.end() || !it->second) && optional) {
      logMessage(log, 'W', "BE-Matica: {} not found, {} disabled", w.name,
               w.out == reinterpret_cast<void **>(&gSelectSlot) ? "auto-select"
               : w.out == &useOn ? "auto-sneak"
               : restockSig ? "client-restock"
               : shulkerSig ? "shulker-restock"
               : w.out == &destroyBlock ? "printer break-pause"
               : w.out == &gmTick || w.out == &smTick ? "hands-free printer"
               : w.out == reinterpret_cast<void **>(&gSetBlock) || w.out == reinterpret_cast<void **>(&gMakeCtx) ||
                       w.out == reinterpret_cast<void **>(&gStateByName)
                   ? "orientation"
                   : "auto-pick");
      continue;
    }
    if (it == found.end() || !it->second) {
      error = std::string("game function not found: ") + w.name;
      return false;
    }
    *w.out = reinterpret_cast<void *>(it->second);
    logMessage(log, 'I', "BE-Matica: {} at {:#x}", w.name, it->second);
  }
  gNetMgr.function = reinterpret_cast<void *>(gInitOpenContainer);
  if (pl::memory::hook(build, reinterpret_cast<void *>(&buildBlockDetour), reinterpret_cast<void **>(&gBuildOrig)) != 0) {
    error = "could not hook block placement";
    return false;
  }
  gBuildTarget = build;
  if (pl::memory::hook(use, reinterpret_cast<void *>(&useItemDetour), reinterpret_cast<void **>(&gUseOrig)) != 0) {
    error = "could not hook item use";
    return false;
  }
  gUseTarget = use;
  installFacingHooks(log);
  if (useOn) {
    if (pl::memory::hook(useOn, reinterpret_cast<void *>(&useItemOnDetour), reinterpret_cast<void **>(&gUseOnOrig)) == 0) {
      gUseOnTarget = useOn;
    } else {
      logMessage(log, 'W', "BE-Matica: could not hook UseItemOn, auto-sneak disabled");
    }
  }
  if (serverTick) {
    if (pl::memory::hook(serverTick, reinterpret_cast<void *>(&serverTickDetour), reinterpret_cast<void **>(&gServerTickOrig)) == 0) {
      gServerTickTarget = serverTick;
    } else {
      logMessage(log, 'W', "BE-Matica: could not hook ServerPlayerTick, inventory-move disabled");
    }
  }
  if (destroyBlock) {
    if (pl::memory::hook(destroyBlock, reinterpret_cast<void *>(&destroyBlockDetour), reinterpret_cast<void **>(&gDestroyOrig)) == 0) {
      gDestroyTarget = destroyBlock;
    } else {
      logMessage(log, 'W', "BE-Matica: could not hook DestroyBlock, printer break-pause disabled");
    }
  }
  if (gmTick) {
    if (pl::memory::hook(gmTick, reinterpret_cast<void *>(&gameModeTickDetour), reinterpret_cast<void **>(&gGameModeTickOrig)) == 0) {
      gGameModeTickTarget = gmTick;
    } else {
      logMessage(log, 'W', "BE-Matica: could not hook GameModeTick, creative hands-free printer disabled");
    }
  }
  if (smTick) {
    if (pl::memory::hook(smTick, reinterpret_cast<void *>(&survivalModeTickDetour), reinterpret_cast<void **>(&gSurvivalModeTickOrig)) == 0) {
      gSurvivalModeTickTarget = smTick;
    } else {
      logMessage(log, 'W', "BE-Matica: could not hook SurvivalModeTick, survival hands-free printer disabled");
    }
  }
  return true;
}

}  // namespace

void installAsync(pl::log::Logger &log, std::function<void(const std::string &)> message,
                  std::function<void()> layerDone, std::function<void(bool, const std::string &)> done) {
  gMessage = std::move(message);
  gLayerDone = std::move(layerDone);
  gLog = &log;
  std::thread([&log, done = std::move(done)] {
    std::string error;
    const bool ok = install(log, error);
    done(ok, error);
  }).detach();
}

void uninstall() {
  if (gBuildTarget) pl::memory::unhook(gBuildTarget, reinterpret_cast<void *>(&buildBlockDetour));
  gBuildTarget = nullptr;
  if (gUseTarget) pl::memory::unhook(gUseTarget, reinterpret_cast<void *>(&useItemDetour));
  gUseTarget = nullptr;
  if (gServerTickTarget) pl::memory::unhook(gServerTickTarget, reinterpret_cast<void *>(&serverTickDetour));
  gServerTickTarget = nullptr;
  if (gUseOnTarget) pl::memory::unhook(gUseOnTarget, reinterpret_cast<void *>(&useItemOnDetour));
  gUseOnTarget = nullptr;
  if (gDestroyTarget) pl::memory::unhook(gDestroyTarget, reinterpret_cast<void *>(&destroyBlockDetour));
  gDestroyTarget = nullptr;
  if (gGameModeTickTarget) pl::memory::unhook(gGameModeTickTarget, reinterpret_cast<void *>(&gameModeTickDetour));
  gGameModeTickTarget = nullptr;
  if (gSurvivalModeTickTarget) pl::memory::unhook(gSurvivalModeTickTarget, reinterpret_cast<void *>(&survivalModeTickDetour));
  gSurvivalModeTickTarget = nullptr;
  const std::array<void *, 3> detours{reinterpret_cast<void *>(&placementDetour<0>), reinterpret_cast<void *>(&placementDetour<1>),
                                      reinterpret_cast<void *>(&placementDetour<2>)};
  for (size_t i = 0; i < gPlacementTarget.size(); ++i) {
    if (gPlacementTarget[i]) pl::memory::unhook(gPlacementTarget[i], detours[i]);
    gPlacementTarget[i] = nullptr;
  }
  gFacingHooks.store(0);
}

void setEnabled(bool enabled) { gEnabled = enabled; }
void setAirPlace(bool on) { gAirPlace = on; }
void captureHeldOnce(std::function<void(const std::string &)> done) {
  std::lock_guard lock(gCaptureMu);
  gCapture = std::move(done);
}

void setAutoSelect(bool on) { gAutoSelect = on; }
void setRestock(bool on) { gRestock = on; }
void setRestockFromShulkers(bool on) { gRestockShulker = on; }
const void *blockWithStates(const BlockState &bs, const View &view) {
  if (!gLookup || !gRegistry) return nullptr;
  const void *type = blockTypeOf(bs.name);
  void *base = type ? const_cast<void *>(defaultBlock(type)) : nullptr;
  if (!base || bs.states.items.empty() || !gStateByName) return base;
  OrientJob job{};
  fillWants(bs, view, job);
  const Permutation perm = permutationFor(base, untag(type), bs.name, job.want, job.unsupported);
  if (!perm.error.empty()) {
    trace("EasyPlace: hologram {} {} -> default state ({})", shortName(bs.name), job.desc, perm.error);
    return base;
  }
  return reinterpret_cast<const void *>(perm.raw);
}

void setStateKeys(std::vector<std::string> keys) {
  std::lock_guard lock(gKeysMu);
  gStateKeys = std::move(keys);
}

bool statesOf(const void *block, nbt::Tag &states, bool *complete) {
  const StateLayout &L = layout();
  uintptr_t type = 0;
  uint16_t data = 0;
  if (!L.ok || !gStateByName || !block || !readPtr(static_cast<const char *>(block) + off::Block_blockType, type) ||
      !safeRead(static_cast<const char *>(block) + L.data, &data, 2))
    return false;
  const TypeStates &ts = typeStates(type, L);
  for (const auto &s : ts.states) {
    const uint32_t value = (data & s.d.mask) >> (s.d.end + 1 - s.d.bits);
    if (value >= s.d.count) continue;
    nbt::Tag tag = s.values->tagId == 8 ? nbt::makeString(s.values->text[value])
                                         : nbt::makeInt(s.values->tagId == 1 ? nbt::Type::Byte
                                                        : s.values->tagId == 2 ? nbt::Type::Short
                                                                               : nbt::Type::Int, value);
    nbt::put(states, s.key, std::move(tag));
  }
  if (complete) *complete = ts.permutations > 0 && ts.combinations == ts.permutations;
  return true;
}

namespace {
// The local player: the ClientInstance (a LevelRenderer field) points at it. Class names are stripped since 1.26.70,
// so it is the field holding an object that has a Level and a Dimension and isn't the ServerPlayer.
void *localPlayer(const void *levelRenderer) {
  static std::atomic<int> field{-1};
  const void *client = nullptr;
  if (!levelRenderer || !safeRead(static_cast<const char *>(levelRenderer) + off::LevelRenderer_clientInstance, &client, 8) || !client)
    return nullptr;
  auto isLocal = [](const void *p) {
    return p && !isServerPlayer(p) && gLevel.find(p, 0x100, 0x400) >= 0 && gDimension.find(p, 0x100, 0x400) >= 0;
  };
  int f = field.load();
  if (f < 0) {
    for (unsigned off = 0; off < 0x1000 && f < 0; off += 8) {
      void *p = nullptr;
      if (safeRead(static_cast<const char *>(client) + off, &p, 8) && isLocal(p)) f = static_cast<int>(off);
    }
    if (f < 0) return nullptr;
    field = f;
  }
  void *player = nullptr;
  return safeRead(static_cast<const char *>(client) + f, &player, 8) && isLocal(player) ? player : nullptr;
}
}  // namespace

bool inventoryCounts(const void *levelRenderer, std::map<std::string, size_t> &out) {
  void *player = localPlayer(levelRenderer);
  InventoryView view;
  if (!player || !inventoryView(player, view)) return false;
  out.clear();
  for (int slot = 0; slot < 36; ++slot) {  // hotbar and main inventory
    const void *stack = itemAt(view, slot);
    uint8_t count = 0;
    if (!stackHasItem(stack) || !safeRead(static_cast<const char *>(stack) + off::ItemStack_count, &count, 1) || count > 100) continue;
    if (const std::string name = itemName(itemOf(stack)); !name.empty()) out[name] += count;
  }
  return true;
}

void setPrinter(bool on) {
  gPrinter = on;
  if (!on) {
    std::lock_guard lock(gPrinterMu);
    gPrinterState.reset();
  }
}
void setPrinterOnServers(bool on) { gPrinterServers = on; }
void setPrinterHandsFree(bool on) {
  gPrinterHandsFree = on;
  if (!on) {
    std::lock_guard lock(gPrinterMu);
    gPrinterState.reset();
  }
}
void setPrinterRadius(int blocks) {
  gPrinterRadius = std::clamp(blocks, detail::PrinterConfig::kMinRadius, detail::PrinterConfig::kLocalMaxRadius);
}
void setPrinterSkipLiquids(bool on) { gPrinterSkipLiquids = on; }
void paste() {
  if (!currentCaps().serverPaste) {
    say("Paste works in singleplayer or your own world only");
    return;
  }
  gPasteWanted = true;
}
bool inLocalWorld() { return localWorld(); }

}  // namespace bematica::easyplace
