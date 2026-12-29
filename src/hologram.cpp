#include "hologram.hpp"
#include "ghost_brackets.hpp"

#include "cmdbuild.hpp"
#include "easyplace.hpp"
#include "game.hpp"
#include "game_identity.hpp"
#include "game_capture.hpp"
#include "itemmap.hpp"
#include "mesh.hpp"
#include "texresolve.hpp"
#include "textured.hpp"
#include "verify.hpp"

#include "session_log.hpp"
#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>
#include <fmt/format.h>
#include <sys/uio.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <atomic>
#include <chrono>
#include <map>
#include <string>
#include <string_view>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bematica::hologram {
namespace {

using namespace game;

constexpr size_t kQuadBatch = 4096;        // 16384 vertices/batch (well under 65535 16-bit index limit; 8x fewer draw calls)
constexpr size_t kLineBatch = 8192;        // 16384 vertices/batch
constexpr size_t kMaxDrawQuads = 32768;    // nearest-first per-frame face cap (<= 8 batches even on the biggest builds)
constexpr size_t kMaxDrawLines = 24576;    // nearest-first per-frame block-outline cap (<= 3 batches)
constexpr float kQuadDrawRadius = 192.0f;  // blocks around camera for box faces
constexpr float kLineDrawRadius = 48.0f;   // blocks around camera for per-block outlines
constexpr int64_t kMaxDrawUs = 4000;       // hard per-frame Tessellator submission budget (us)

// Given to hook() directly, never through a local: the preloader rewrites it when any mod hooks the same function.
std::atomic<RenderLevelFn> gRenderLevelOrig{nullptr};
void *gRenderLevelTarget = nullptr;
TessBeginFn gBegin = nullptr;
TessColorFn gColor = nullptr;
TessVertexFn gVertex = nullptr;
RenderMeshFn gRenderMesh = nullptr;

// Written by the UI thread, read by the render thread.
std::mutex gMu;
std::shared_ptr<const Structure> gStructure;
std::shared_ptr<const HologramMesh> gMesh;
std::array<int, 3> gOrigin{};
View gView;
Vec3f gCamera{};
bool gHaveCamera = false;
std::array<int, 2> gForward{0, 1};  // the player's facing along X / Z, snapped to the nearer axis (guarded by gMu)
std::atomic_bool gPlaceAtPlayer{false};
pl::log::Logger *gLog = nullptr;
std::atomic_bool gVisible{true};
std::atomic<float> gAlpha{0.45f};
std::atomic_bool gOutlines{true}, gFill{true};
std::unordered_set<uint64_t> gPlaced;  // world positions already built correctly (guarded by gMu)
std::unordered_set<uint64_t> gDry;     // of those, the ones still lacking their water (guarded by gMu)
std::unordered_map<uint64_t, verify::Cell> gMarks;  // built cells that are wrong or extra (guarded by gMu)
std::shared_ptr<const verify::Markers> gMarkMesh;   // their markers, rebuilt with the mesh (guarded by gMu)
VerifySettings gVerify;                             // guarded by gMu
guides::Settings gGuides;                           // guarded by gMu
std::function<void(const verify::Counts &, size_t)> gVerifyListener;  // guarded by gMu
std::vector<uint64_t> gPending;        // positions placed since the last check (guarded by gMu)
bool gFullCheck = true;                 // check every shown block once (guarded by gMu)
size_t gTotal = 0;                      // shown structure blocks, counted by the full check (guarded by gMu)
std::function<void(size_t, size_t)> gProgress;  // guarded by gMu
std::function<void(std::array<int, 3>)> gOriginListener;  // guarded by gMu
std::array<int, 3> gReportedOrigin{};                     // last origin given to it (guarded by gMu)
bool gOriginReported = false;                             // guarded by gMu
GetBlockFn gGetBlock = nullptr;
BlockRegistryFn gRegistry = nullptr;
BlockLookupFn gLookup = nullptr;

// Capture (guarded by gMu): the selected corners, the last block the crosshair hit, the running job, the inventory listener.
std::optional<std::array<int, 3>> gSelect[2];
std::atomic_bool gSelecting{false};
bool gHaveLook = false;
std::array<int, 3> gLookCell{};
struct CaptureJob {
  Capture cap;
  std::function<void(size_t, size_t)> progress;
  std::function<void(CaptureOutcome &&)> done;
  int lastPct = -1;
  bool started = false, chunkCheck = false;
  unsigned chunkSlot = 0;
  std::unordered_map<uint64_t, bool> chunkCache;  // packed (cx, cz) -> loaded (render thread only)
};
std::shared_ptr<CaptureJob> gJob;
std::function<void(const std::map<std::string, size_t> &)> gInventoryListener;

// What the look-at card last showed (guarded by gMu). A new listener forgets it so the card refreshes.
struct LookKey {
  bool valid = false;
  uintptr_t type = 0;  // untagged BlockType under the crosshair
  std::shared_ptr<const Structure> structure;
  int32_t palette = -1;  // the structure's palette index for that cell, -1 when it wants nothing there
  bool extensionArm = false;
  bool ghost = false;    // the crosshair is on an unplaced ghost block at `cell`; `type` is then the world's block there
  std::array<int, 3> cell{};
  bool operator==(const LookKey &o) const = default;
};
LookKey gLookKey;
std::function<void(const LookInfo &)> gLookListener;  // guarded by gMu

bool finite(const Vec3f &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

constexpr size_t kMaxMarkers = 4000;

int unpackAxis(uint64_t v) { return static_cast<int>(v & 0x100000 ? static_cast<int64_t>(v) - 0x200000 : static_cast<int64_t>(v)); }

void rebuildLocked() {
  // With the textured view on and the atlas ready the mesh also carries the texture coordinates of every face.
  const auto atlas = textured::atlasWanted() ? textured::atlas() : nullptr;
  std::optional<TextureResolver> resolver;
  if (atlas) resolver.emplace(*atlas);
  // Right block, wrong states: hidden like a built one unless orientation markers show it. A wrong block replaces its
  // ghost by a marker. Both only while the verifier is on; off, only same-type cells are hidden, as before.
  std::unordered_set<uint64_t> extraHidden;
  std::vector<verify::Marked> marked;
  for (const auto &[key, kind] : gMarks) {
    using verify::Cell;
    const bool marker = gVerify.on && (kind == Cell::WrongType ? gVerify.wrongBlock
                                       : kind == Cell::WrongState ? gVerify.wrongOrientation : gVerify.extra);
    if (kind != Cell::Extra && (marker || kind == Cell::WrongState)) extraHidden.insert(key);
    if (marker) marked.push_back({unpackAxis(key >> 42), unpackAxis((key >> 21) & 0x1FFFFF), unpackAxis(key & 0x1FFFFF), kind});
  }
  const std::unordered_set<uint64_t> *hiddenPtr = &gPlaced;
  if (!extraHidden.empty()) {
    extraHidden.insert(gPlaced.begin(), gPlaced.end());
    hiddenPtr = &extraHidden;
  }
  const bool needOutlines = gOutlines.load(std::memory_order_relaxed);
  gMarkMesh = marked.empty() ? nullptr : std::make_shared<const verify::Markers>(verify::buildMarkers(marked, kMaxMarkers));
  gMesh = gStructure ? std::make_shared<const HologramMesh>(
                           buildMesh(*gStructure, gOrigin, gView, kMaxMeshQuads, hiddenPtr, resolver ? &*resolver : nullptr, needOutlines,
                                     &gDry))
                     : nullptr;
  static const Structure *warned = nullptr;
  if (gMesh && gMesh->truncated && gLog && warned != gStructure.get()) {
    warned = gStructure.get();
    logMessage(*gLog, 'W', "Hologram: structure too big, only the first {} faces are shown", gMesh->quads.size());
  }
}

void submit(void *screenContext, void *tess, void *material) {
  char scratch[0x58]{};  // the game writes per-draw state here
  gRenderMesh(screenContext, tess, material, scratch);
}

void drawQuads(void *sc, void *tess, void *mat, const std::vector<Quad> &quads, const Vec3f &cam, float alpha,
               size_t maxCount = SIZE_MAX, std::chrono::steady_clock::time_point deadline = {}) {
  const size_t limit = std::min(quads.size(), maxCount);
  for (size_t from = 0; from < limit; from += kQuadBatch) {
    if (from > 0 && deadline != std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now() >= deadline) break;
    const size_t to = std::min(limit, from + kQuadBatch);
    gBegin(tess, nullptr, QuadList, static_cast<int>((to - from) * 4), 0);
    float lr = -1.0f, lg = -1.0f, lb = -1.0f, la = -1.0f;
    for (size_t i = from; i < to; ++i) {
      const Quad &q = quads[i];
      if (q.r != lr || q.g != lg || q.b != lb || q.opacity != la) {
        gColor(tess, q.r, q.g, q.b, alpha * q.opacity);
        lr = q.r, lg = q.g, lb = q.b, la = q.opacity;
      }
      for (const auto &v : q.v) gVertex(tess, v.x - cam.x, v.y - cam.y, v.z - cam.z);
    }
    submit(sc, tess, mat);
  }
}

void drawSectionQuads(void *sc, void *tess, void *mat, const HologramMesh &mesh, const std::vector<uint32_t> &secIndices,
                      const Vec3f &cam, float alpha, std::chrono::steady_clock::time_point deadline, const NativeCoverage *native) {
  size_t inBatch = 0, total = 0;
  float lr = -1.0f, lg = -1.0f, lb = -1.0f, la = -1.0f;
  auto flush = [&] {
    if (!inBatch) return;
    submit(sc, tess, mat);
    inBatch = 0;
    lr = lg = lb = la = -1.0f;
  };
  for (uint32_t si : secIndices) {
    const MeshSection &sec = mesh.sections[si];
    const size_t end = sec.quadStart + sec.quadCount;
    for (size_t i = sec.quadStart; i < end && total < kMaxDrawQuads; ++i) {
      if (native && native->covered[i]) continue;
      ++total;
      if (inBatch == 0) {
        if (std::chrono::steady_clock::now() >= deadline) return;
        gBegin(tess, nullptr, QuadList, static_cast<int>(kQuadBatch * 4), 0);
      }
      const Quad &q = mesh.quads[i];
      if (q.r != lr || q.g != lg || q.b != lb || q.opacity != la) {
        gColor(tess, q.r, q.g, q.b, alpha * q.opacity);
        lr = q.r, lg = q.g, lb = q.b, la = q.opacity;
      }
      for (const auto &v : q.v) gVertex(tess, v.x - cam.x, v.y - cam.y, v.z - cam.z);
      if (++inBatch == kQuadBatch) flush();
    }
    if (total >= kMaxDrawQuads) break;
  }
  flush();
}

void drawLines(void *sc, void *tess, void *mat, const std::vector<Line> &lines, const Vec3f &cam,
               std::array<float, 4> rgba = {0.3f, 0.75f, 1.0f, 1.0f}, size_t maxCount = SIZE_MAX,
               std::chrono::steady_clock::time_point deadline = {}) {
  const size_t limit = std::min(lines.size(), maxCount);
  for (size_t from = 0; from < limit; from += kLineBatch) {
    if (from > 0 && deadline != std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now() >= deadline) break;
    const size_t to = std::min(limit, from + kLineBatch);
    gBegin(tess, nullptr, LineList, static_cast<int>((to - from) * 2), 0);
    gColor(tess, rgba[0], rgba[1], rgba[2], rgba[3]);
    for (size_t i = from; i < to; ++i) {
      const Line &l = lines[i];
      gVertex(tess, l.a.x - cam.x, l.a.y - cam.y, l.a.z - cam.z);
      gVertex(tess, l.b.x - cam.x, l.b.y - cam.y, l.b.z - cam.z);
    }
    submit(sc, tess, mat);
  }
}

void drawSectionLines(void *sc, void *tess, void *mat, const HologramMesh &mesh, const std::vector<uint32_t> &secIndices,
                      const Vec3f &cam, std::array<float, 4> rgba, std::chrono::steady_clock::time_point deadline) {
  size_t inBatch = 0, total = 0;
  auto flush = [&] {
    if (!inBatch) return;
    submit(sc, tess, mat);
    inBatch = 0;
  };
  for (uint32_t si : secIndices) {
    const MeshSection &sec = mesh.sections[si];
    const size_t end = std::min(mesh.blockLines.size(), static_cast<size_t>(sec.lineStart) + sec.lineCount);
    for (size_t i = sec.lineStart; i < end && total < kMaxDrawLines; ++i, ++total) {
      if (inBatch == 0) {
        if (total > 0 && std::chrono::steady_clock::now() >= deadline) return;
        gBegin(tess, nullptr, LineList, static_cast<int>(kLineBatch * 2), 0);
        gColor(tess, rgba[0], rgba[1], rgba[2], rgba[3]);
      }
      const Line &l = mesh.blockLines[i];
      gVertex(tess, l.a.x - cam.x, l.a.y - cam.y, l.a.z - cam.z);
      gVertex(tess, l.b.x - cam.x, l.b.y - cam.y, l.b.z - cam.z);
      if (++inBatch == kLineBatch) flush();
    }
    if (total >= kMaxDrawLines) break;
  }
  flush();
}

template <typename T> T at(void *base, unsigned offset) {
  T v;
  std::memcpy(&v, static_cast<char *>(base) + offset, sizeof(T));
  return v;
}

// Copies 4 floats from a pointer that may not be valid: a bad address fails instead of crashing.
bool readColor(const float *src, float out[4]) {
  iovec local{out, 4 * sizeof(float)}, remote{const_cast<float *>(src), 4 * sizeof(float)};
  return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(4 * sizeof(float));
}

bool looksLikeColor(const float *c) {
  float v[4];
  if (!readColor(c, v)) return false;
  for (float x : v)
    if (!(x >= 0.0f && x <= 1.0f)) return false;
  return true;
}

// One line on the first drawn frame, to check this version's offsets against where the player stands.
void logFirstFrame(void *screenContext, char *lrp, const Vec3f &cam, void *faceMat, void *lineMat) {
  static std::atomic_bool logged{false};
  if (logged.exchange(true)) return;
  auto tint = [&](unsigned offset) {
    float c[4];
    if (!readColor(at<float *>(screenContext, offset), c)) return std::string("unreadable");
    return fmt::format("{:.2f} {:.2f} {:.2f} {:.2f}", c[0], c[1], c[2], c[3]);
  };
  androidInfo("Hologram first frame: camera %.2f %.2f %.2f (vec@0x614 %.2f %.2f %.2f), face material %p %p, "
                      "line material %p %p, tint %s",
                      cam.x, cam.y, cam.z, at<float>(lrp, 0x614), at<float>(lrp, 0x618), at<float>(lrp, 0x61c),
                      at<void *>(faceMat, 0), at<void *>(faceMat, 8), at<void *>(lineMat, 0), at<void *>(lineMat, 8),
                      tint(0x30).c_str());
}

// Copies memory that may not be mapped: a bad address fails instead of crashing.
bool safeRead(const void *src, void *dst, size_t n) {
  iovec local{dst, n}, remote{reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(src) & 0x00FFFFFFFFFFFFFFULL), n};
  return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(n);
}

// On 1.26.70.3 BlockSource's vtable shifted +8: getBlock is at slot 0x10 (shared by BlockSource and its subclass),
// and setBlock moved from 0xF8 to 0x100 (off::BlockSource_vtSetBlock). Matching getBlock at 0x10 works on both
// BlockSource vtables and even when optional BlockSourceSetBlock isn't resolved; setBlock at 0x100 / legacy 0xF8 stay
// as fallbacks.
VirtualIdentity gLevel{off::Level_vtGetHitResult}, gSourceGet{0x10}, gSource{off::BlockSource_vtSetBlock};

void *levelOf(const char *levelRenderer) {
  static int levelField = -1;
  void *level = gLevel.field(levelRenderer, levelField);
  if (!level) {
    static game::Retry retry(250, 4000);
    const int64_t now = game::steadyMs();
    if (!retry.due(now)) return nullptr;
    levelField = gLevel.find(levelRenderer, 0, 0x1000);
    level = gLevel.field(levelRenderer, levelField);
    if (!level) return retry.failed(now), nullptr;
    retry.succeeded();
  }
  return level;
}

bool aimRay(const char *levelRenderer, Vec3f &eye, Vec3f &dir, int32_t &hitType, BlockPos &hitPos) {
  void *level = levelOf(levelRenderer);
  if (!level) return false;
  const char *hr = static_cast<const char *>(reinterpret_cast<GetHitResultFn>(gLevel.function)(level));
  // Read rayStart (0x0), rayDir (0xC), type (0x18), pos (0x20) in one syscall instead of four.
  static_assert(off::HitResult_pos + sizeof(BlockPos) <= 0x2C);
  unsigned char raw[0x2C];
  if (!hr || !safeRead(hr, raw, sizeof(raw))) return false;
  Vec3f d{};
  std::memcpy(&eye, raw + off::HitResult_rayStart, sizeof(eye));
  std::memcpy(&d, raw + off::HitResult_rayDir, sizeof(d));
  std::memcpy(&hitType, raw + off::HitResult_type, sizeof(hitType));
  std::memcpy(&hitPos, raw + off::HitResult_pos, sizeof(hitPos));
  const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
  if (!(len > 1e-4f) || !finite(eye)) return false;
  dir = {d.x / len, d.y / len, d.z / len};
  return true;
}

void *blockSource(const char *levelRenderer) {
  static int offset = -1;
  static bool onPlayer = false;
  static const VirtualIdentity *matchedId = nullptr;
  const char *player = nullptr;
  safeRead(levelRenderer + off::LevelRenderer_levelRendererPlayer, &player, sizeof(player));
  if (matchedId)
    if (void *source = matchedId->field(onPlayer ? player : levelRenderer, offset)) return source;
  static game::Retry retry(250, 4000);
  const int64_t now = game::steadyMs();
  if (!retry.due(now)) return nullptr;
  static VirtualIdentity legacySource{0xF8};
  legacySource.function = gSource.function;
  for (const VirtualIdentity *id : {&gSourceGet, &gSource, &legacySource}) {
    if (!id->function) continue;
    for (const char *owner : {levelRenderer, player}) {
      offset = id->find(owner, 0, 0x1000);
      if (offset >= 0) {
        onPlayer = owner == player;
        matchedId = id;
        retry.succeeded();
        return id->field(owner, offset);
      }
    }
  }
  retry.failed(now);
  return nullptr;
}

// BlockType of a block name, untagged. Render thread only.
uintptr_t typeOf(const std::string &name) {
  static std::unordered_map<std::string, uintptr_t> types;
  auto it = types.find(name);
  if (it != types.end()) return it->second;
  const HashedString hs(name);
  const uintptr_t t = reinterpret_cast<uintptr_t>(gLookup(gRegistry(), &hs)) & 0x00FFFFFFFFFFFFFFULL;
  types.emplace(name, t);
  return t;
}

// A world block's type with powered/unlit forms folded onto the form the item places (see itemmap::kPoweredForms): a
// repeater the circuit has switched on still counts as built. Render thread only.
uintptr_t familyOf(uintptr_t type) {
  static std::unordered_map<uintptr_t, uintptr_t> folded;
  if (folded.empty())
    for (const auto &f : itemmap::kPoweredForms)
      if (const uintptr_t saved = typeOf("minecraft:" + std::string(f.saved)))
        folded.emplace(saved, typeOf("minecraft:" + std::string(f.placed)));
  const auto it = folded.find(type);
  return it != folded.end() ? it->second : type;
}

uintptr_t untag(const void *p) { return reinterpret_cast<uintptr_t>(p) & 0x00FFFFFFFFFFFFFFULL; }

// Block types a placement just replaces (air and the like). Render thread only.
bool clearType(uintptr_t type) {
  static std::unordered_set<uintptr_t> types;
  if (types.empty())
    for (const char *n : {"air", "water", "flowing_water", "lava", "flowing_lava", "short_grass", "tall_grass"})
      if (const uintptr_t t = typeOf(std::string("minecraft:") + n)) types.insert(t);
  return types.count(type) > 0;
}

// The verifier's scan of the world against the structure, render thread only. Cells are numbered over the shown box
// (viewSize) x-major, then y, then z.
verify::Scanner gScan;
std::array<int, 3> gScanOrigin{}, gScanSize{};
View gScanView;
SliceFilter gScanFilter;
std::vector<uintptr_t> gPaletteTypes;                  // palette index -> untagged BlockType* (avoids string hash per cell)
std::vector<uint8_t> gPaletteHasStatic;                // palette index -> hasStaticStates(s.palette[k])
std::unordered_map<uintptr_t, uintptr_t> gBlockTypes;  // untagged Block* -> untagged BlockType* (avoids process_vm_readv per cell)
std::unordered_map<uintptr_t, nbt::Tag> gWorldStates;  // untagged Block* -> decoded states via easyplace::statesOf
struct StateMatchKey {
  int32_t palette;
  uintptr_t block;
  bool operator==(const StateMatchKey &) const = default;
};
struct StateMatchHash {
  size_t operator()(const StateMatchKey &k) const {
    return std::hash<uint64_t>()(static_cast<uint64_t>(static_cast<uint32_t>(k.palette)) * 0x9E3779B97F4A7C15ULL ^ k.block);
  }
};
std::unordered_map<StateMatchKey, bool, StateMatchHash> gStateMatch;

uintptr_t blockTypeCached(const void *block);

// Whether the world's second block layer at `pos` holds water. BlockSource's vtable slot 0x18 is getBlock(pos, layer),
// which tail-calls slot 0x10 (getBlock) for layer 0 and slot 0x28 (the extra block) for layer 1; those exact
// instructions (same in 1.26.70.3 and 1.26.71.1) are checked before slot 0x28 is trusted. Unknown layout: true,
// so no cell is ever reported dry by mistake.
bool worldHasWater(void *source, const BlockPos &pos) {
  static void **checked = nullptr;
  static bool known = false;
  void **vtable = *static_cast<void ***>(source);
  if (vtable != checked) {
    static constexpr uint32_t kByLayer[] = {0x7100045f, 0x540000a0, 0x350000e2, 0xf9400008, 0xf9400902,
                                            0xd61f0040, 0xf9400008, 0xf9401502, 0xd61f0040};
    uint32_t code[std::size(kByLayer)]{};
    checked = vtable;
    known = safeRead(vtable[3], code, sizeof(code)) && std::memcmp(code, kByLayer, sizeof(code)) == 0;
    if (!known && gLog) logMessage(*gLog, 'W', "BE-Matica: the game's water layer can't be read, waterlogging is not checked");
  }
  if (!known) return true;
  const uintptr_t type = blockTypeCached(reinterpret_cast<GetBlockFn>(vtable[5])(source, pos));
  return !type || type == typeOf("minecraft:water") || type == typeOf("minecraft:flowing_water");
}

// Compares only the structure's non-dynamic states against the world Block's decoded states (avoids false WrongState
// markers on dynamic states like door open_bit / redstone_signal and when blockWithStates falls back to default state).
bool sameStaticState(int32_t want, const BlockState &bs, const void *block) {
  const uintptr_t key = untag(block);
  if (!key) return true;
  if (const auto it = gStateMatch.find({want, key}); it != gStateMatch.end()) return it->second;
  const nbt::Tag *actual = nullptr;
  if (const auto it = gWorldStates.find(key); it != gWorldStates.end()) {
    actual = &it->second;
  } else {
    nbt::Tag decoded = nbt::makeCompound();
    if (!easyplace::statesOf(block, decoded)) return true;  // layout not ready yet: do not cache or false-positive
    if (gWorldStates.size() < 4096) actual = &gWorldStates.emplace(key, std::move(decoded)).first->second;
    else return verify::statesMatch(bs, gScanView, decoded);
  }
  const bool match = verify::statesMatch(bs, gScanView, *actual);
  if (gStateMatch.size() < 16384) gStateMatch.emplace(StateMatchKey{want, key}, match);
  return match;
}

uintptr_t blockTypeCached(const void *block) {
  const uintptr_t key = untag(block);
  if (!key) return 0;
  if (const auto it = gBlockTypes.find(key); it != gBlockTypes.end()) return it->second;
  const void *type = nullptr;
  if (!safeRead(static_cast<const char *>(block) + off::Block_blockType, &type, 8) || !type) return 0;
  const uintptr_t wt = untag(type);
  if (gBlockTypes.size() < 8192) gBlockTypes.emplace(key, wt);
  return wt;
}

std::array<int, 3> scanCell(size_t i) {
  const int sz = gScanSize[2], sy = gScanSize[1];
  return {gScanOrigin[0] + static_cast<int>(i / (static_cast<size_t>(sy) * sz)), gScanOrigin[1] + static_cast<int>(i / sz % sy),
          gScanOrigin[2] + static_cast<int>(i % sz)};
}

// How the world's block at `world` compares with what the structure wants there; `last` when it can't be read.
verify::Cell cellState(void *source, const Structure &s, std::array<int, 3> world, verify::Cell last) {
  bool wantsAir;
  const int32_t want = expectedAt(s, gScanOrigin, gScanView, gScanFilter, world, &wantsAir);
  if (want < 0 && !wantsAir) return verify::Cell::Skip;
  const void *block = gGetBlock(source, BlockPos{world[0], world[1], world[2]});
  const uintptr_t worldType = blockTypeCached(block);
  if (!worldType) return last;
  if (want < 0) return verify::classify(false, clearType(worldType), false, false);
  const BlockState &bs = s.palette[want];
  const uintptr_t family = familyOf(worldType);
  const uintptr_t wantType = static_cast<size_t>(want) < gPaletteTypes.size() ? gPaletteTypes[want] : typeOf(bs.name);
  const bool sameType = family == wantType;
  bool sameState = true;
  // Powered forms were folded onto the placed one, so their states differ by design.
  const bool checkStatic =
      static_cast<size_t>(want) < gPaletteHasStatic.size() ? gPaletteHasStatic[want] != 0 : verify::hasStaticStates(bs);
  if (sameType && family == worldType && checkStatic) sameState = sameStaticState(want, bs, block);
  const verify::Cell cell = verify::classify(true, !sameType && clearType(worldType), sameType, sameState);
  if (cell == verify::Cell::Correct && waterAt(s, gScanOrigin, gScanView, gScanFilter, world) >= 0 &&
      !worldHasWater(source, BlockPos{world[0], world[1], world[2]}))
    return verify::Cell::NeedsWater;
  return cell;
}

// Checks the world against the structure on the render thread through the level renderer's BlockSource: positions
// placed since the last frame at once, everything else by a scan limited to ~1.5 ms a frame, repeated 4 times a second
// once it has covered the whole box. Built cells leave the ghost mesh; wrong ones become markers.
void refreshPlaced(const char *levelRenderer, const Structure &s) {
  using Clock = std::chrono::steady_clock;
  using verify::Cell;
  static Clock::time_point nextSweep, nextRebuild, nextReport;
  static bool dirty = false;  // the hidden set or markers changed, the mesh is stale
  static verify::Counts lastCounts;
  static size_t lastBuilt = SIZE_MAX, lastTotal = SIZE_MAX;
  std::vector<uint64_t> pending;
  bool full;
  std::array<int, 3> origin;
  View view;
  {
    std::lock_guard lock(gMu);
    full = gFullCheck;
    gFullCheck = false;
    pending.swap(gPending);
    origin = gOrigin, view = gView;
  }
  if (full) {  // after showing or moving: start the scan over
    const auto size = viewSize(s, view);
    gScan.reset(static_cast<size_t>(size[0]) * size[1] * size[2]);
    gScanOrigin = origin, gScanSize = size, gScanView = view;
    gScanFilter = makeSliceFilter(s, view);
    gBlockTypes.clear();
    gWorldStates.clear();
    gStateMatch.clear();
    gPaletteTypes.resize(s.palette.size());
    gPaletteHasStatic.resize(s.palette.size());
    for (size_t k = 0; k < s.palette.size(); ++k) {
      gPaletteTypes[k] = typeOf(s.palette[k].name);
      gPaletteHasStatic[k] = verify::hasStaticStates(s.palette[k]) ? 1 : 0;
    }
    nextSweep = {};
    const size_t total = countWanted(s, view);
    std::lock_guard lock(gMu);
    gTotal = total;
  }
  if (pending.empty() && gScan.size() == 0) return;
  void *source = blockSource(levelRenderer);
  if (!source) return;
  struct Delta {
    uint64_t key;
    Cell from, to;
  };
  std::vector<Delta> deltas;
  auto record = [&](size_t i, Cell from, Cell to) {
    const auto c = scanCell(i);
    deltas.push_back({packWorld(c[0], c[1], c[2]), from, to});
  };
  for (uint64_t key : pending) {  // just placed
    const std::array<int, 3> c{unpackAxis(key >> 42), unpackAxis((key >> 21) & 0x1FFFFF), unpackAxis(key & 0x1FFFFF)};
    const int dx = c[0] - gScanOrigin[0], dy = c[1] - gScanOrigin[1], dz = c[2] - gScanOrigin[2];
    if (dx < 0 || dy < 0 || dz < 0 || dx >= gScanSize[0] || dy >= gScanSize[1] || dz >= gScanSize[2]) continue;
    const size_t i = (static_cast<size_t>(dx) * gScanSize[1] + dy) * gScanSize[2] + dz;
    const Cell was = gScan.state(i), now = cellState(source, s, c, was);
    if (gScan.set(i, now)) record(i, was, now);
    if (gLog) logMessage(*gLog, 'I', "Hologram: placement {} {} {} checks as state {}", c[0], c[1], c[2], static_cast<int>(now));
  }
  if (gScan.size() > 0 && Clock::now() >= nextSweep) {
    const size_t sweeps = gScan.sweeps();
    const auto deadline = Clock::now() + std::chrono::microseconds(1500);
    while (gScan.sweeps() == sweeps && Clock::now() < deadline)
      gScan.step(128, [&](size_t i) { return cellState(source, s, scanCell(i), gScan.state(i)); }, record);
    if (gScan.sweeps() != sweeps) nextSweep = Clock::now() + std::chrono::milliseconds(250);
  }
  std::function<void(size_t, size_t)> progress;
  std::function<void(const verify::Counts &, size_t)> verifyListener;
  verify::Counts counts;
  size_t built, total;
  {
    std::lock_guard lock(gMu);
    if (gFullCheck) return;  // moved while checking: these positions are stale, the next frame redoes it
    auto shown = [](Cell c) { return c != Cell::Missing && c != Cell::Skip; };  // only these change the mesh
    for (const Delta &d : deltas) {
      gPlaced.erase(d.key), gDry.erase(d.key), gMarks.erase(d.key);
      if (d.to == Cell::Correct || d.to == Cell::NeedsWater) gPlaced.insert(d.key);
      if (d.to == Cell::NeedsWater) gDry.insert(d.key);
      else if (d.to == Cell::WrongType || d.to == Cell::WrongState || d.to == Cell::Extra) gMarks[d.key] = d.to;
      dirty |= shown(d.from) || shown(d.to);
    }
    // The scan changes things in bulk, so its changes wait for a quarter second; a placement shows at once.
    // Big structures take long to rebuild, so they wait longer: at most a tenth of the time goes into it.
    if (const auto start = Clock::now(); dirty && (!pending.empty() || start >= nextRebuild)) {
      rebuildLocked();
      const auto end = Clock::now();
      dirty = false, nextRebuild = end + std::max<Clock::duration>(std::chrono::milliseconds(250), (end - start) * 9);
    }
    counts = gScan.counts(), total = gTotal;
    built = counts.correct + (gVerify.on && gVerify.wrongOrientation ? 0 : counts.wrongState);
    progress = gProgress, verifyListener = gVerifyListener;
  }
  // Each report walks the whole structure and redraws the panel, and while chunks load the counts change every frame.
  if (pending.empty() && Clock::now() < nextReport) return;
  nextReport = Clock::now() + std::chrono::milliseconds(250);
  if (progress && (built != lastBuilt || total != lastTotal)) progress(built, total);
  if (verifyListener && (!(counts == lastCounts) || total != lastTotal)) verifyListener(counts, total);
  lastBuilt = built, lastTotal = total, lastCounts = counts;
}

bool placedAt(int x, int y, int z) {
  std::lock_guard lock(gMu);
  return gPlaced.count(packWorld(x, y, z)) > 0;
}

// First ghost block along the ray within `reach` blocks (voxel walk).
bool hoveredCell(const Structure &s, const std::array<int, 3> &origin, const View &view, Vec3f eye, Vec3f dir,
                 const HologramMesh *mesh, std::array<int, 3> &out, float *entry = nullptr) {
  constexpr float reach = 8.0f;
  int c[3] = {static_cast<int>(std::floor(eye.x)), static_cast<int>(std::floor(eye.y)), static_cast<int>(std::floor(eye.z))};
  const float p[3] = {eye.x, eye.y, eye.z}, d[3] = {dir.x, dir.y, dir.z};
  int step[3];
  float tMax[3], tDelta[3];
  for (int k = 0; k < 3; ++k) {
    step[k] = d[k] > 0 ? 1 : -1;
    tDelta[k] = d[k] != 0 ? std::fabs(1.0f / d[k]) : 1e30f;
    const float edge = d[k] > 0 ? c[k] + 1 - p[k] : p[k] - c[k];
    tMax[k] = d[k] != 0 ? edge * tDelta[k] : 1e30f;
  }
  const SliceFilter filter = makeSliceFilter(s, view);
  for (float t = 0; t <= reach;) {
    if ((mesh && mesh->extensionArms.contains(packWorld(c[0], c[1], c[2]))) ||
        (expectedAt(s, origin, view, filter, {c[0], c[1], c[2]}) >= 0 && !placedAt(c[0], c[1], c[2]))) {
      out = {c[0], c[1], c[2]};
      if (entry) *entry = t;
      return true;
    }
    const int k = tMax[0] < tMax[1] ? (tMax[0] < tMax[2] ? 0 : 2) : (tMax[1] < tMax[2] ? 1 : 2);
    t = tMax[k];
    tMax[k] += tDelta[k];
    c[k] += step[k];
  }
  return false;
}

// Entry distance where the aim ray enters a world block's unit cube.
bool rayBlockEntry(Vec3f eye, Vec3f dir, const BlockPos &pos, float &entry) {
  float near = 0.0f, far = 1e30f;
  const float min[3] = {static_cast<float>(pos.x), static_cast<float>(pos.y), static_cast<float>(pos.z)};
  const float max[3] = {min[0] + 1.0f, min[1] + 1.0f, min[2] + 1.0f};
  const float origin[3] = {eye.x, eye.y, eye.z}, direction[3] = {dir.x, dir.y, dir.z};
  for (int k = 0; k < 3; ++k) {
    if (std::fabs(direction[k]) < 1e-6f) {
      if (origin[k] < min[k] || origin[k] > max[k]) return false;
      continue;
    }
    float a = (min[k] - origin[k]) / direction[k], b = (max[k] - origin[k]) / direction[k];
    if (a > b) std::swap(a, b);
    near = std::max(near, a), far = std::min(far, b);
    if (near > far) return false;
  }
  entry = near;
  return far >= 0.0f;
}

// Corner brackets around the hovered ghost block, gently breathing outward. Thin flat strips (both sides) on each face.
void drawHover(void *sc, void *tess, void *mat, const std::array<int, 3> &cell, const Vec3f &cam) {
  static const auto start = std::chrono::steady_clock::now();
  const float secs = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
  const float pulse = 0.5f + 0.5f * std::sin(secs * 6.2832f);
  gBegin(tess, nullptr, QuadList, 6 * 4 * 2 * 2 * 4, 0);
  gColor(tess, 0.38f, 0.44f, 0.91f, 0.95f);
  ghostBrackets(cell, cam, pulse, [&](const auto &q) {
    for (const auto &v : q) gVertex(tess, v.x, v.y, v.z);
    for (auto v = q.rbegin(); v != q.rend(); ++v) gVertex(tess, v->x, v->y, v->z);
  });
  submit(sc, tess, mat);
}

// A libc++ std::string at `at` that spells a "minecraft:" block name, or "". Both layouts are tried (short strings
// inline, long ones behind a pointer), so this doesn't depend on which bit marks the layout in this build.
std::string nameAt(const char *at) {
  unsigned char hdr[24];
  if (!safeRead(at, hdr, sizeof(hdr))) return {};
  uint64_t size = 0, data = 0;
  std::memcpy(&size, hdr + 8, 8), std::memcpy(&data, hdr + 16, 8);
  struct Form {
    const char *text;
    size_t size;
  };
  uint64_t borrowed = 0;
  std::memcpy(&borrowed, hdr, sizeof(borrowed));
  const Form forms[] = {{reinterpret_cast<const char *>(borrowed), static_cast<size_t>(size)}, {at + 1, static_cast<size_t>(hdr[0] >> 1)}, {at + 1, static_cast<size_t>(hdr[0] & 0x7F)},
                        {reinterpret_cast<const char *>(data & 0x00FFFFFFFFFFFFFFULL), static_cast<size_t>(size)}};
  for (const Form &f : forms) {
    if (f.size < 10 || f.size > 128) continue;
    std::string s(f.size, '\0');
    if (!safeRead(f.text, s.data(), f.size) || s.compare(0, 10, "minecraft:") != 0) continue;
    if (std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c < 0x7F; })) return s;
  }
  return {};
}

}  // namespace

std::string nameField(const void *obj, std::atomic<int> &offset) {
  const char *o = static_cast<const char *>(obj);
  if (const int at = offset.load(std::memory_order_relaxed); at >= 0) return nameAt(o + at);
  for (int at = 0; at < 0x200; at += 8)
    if (std::string name = nameAt(o + at); !name.empty()) {
      offset.store(at, std::memory_order_relaxed);
      return name;
    }
  return {};
}

namespace {

// The block name stored in a BlockType, cached per type: found by scanning the first 0x200 bytes once, then read at
// the same offset. "" if the type has no such name.
std::string blockName(uintptr_t type) {
  static std::unordered_map<uintptr_t, std::string> names;  // render thread only
  static int nameOffset = -1;
  if (auto it = names.find(type); it != names.end()) return it->second;
  const char *obj = reinterpret_cast<const char *>(type);
  std::string name = nameOffset >= 0 ? nameAt(obj + nameOffset) : std::string();
  for (int off = 0; nameOffset < 0 && name.empty() && off < 0x200; off += 8) {
    name = nameAt(obj + off);
    if (!name.empty()) {
      nameOffset = off;
      if (gLog) logMessage(*gLog, 'I', "BE-Matica: WAILA name field at +{:#x}", off);
    }
  }
  names.emplace(type, name);
  return name;
}

// "minecraft:oak_planks" -> "Oak Planks".
std::string displayName(const std::string &id) {
  if (isPistonArm(id)) return kExtensionArmLabel;
  std::string out = id.substr(id.find(':') + 1);  // no ':' gives npos + 1 = 0, keeping the whole name
  bool wordStart = true;
  for (char &c : out) {
    if (c == '_') c = ' ', wordStart = true;
    else if (wordStart) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))), wordStart = false;
  }
  return out;
}

// The world's BlockType at a cell, untagged. 0 when it can't be read.
uintptr_t worldType(void *source, const std::array<int, 3> &cell) {
  if (!source) return 0;
  const void *block = gGetBlock(source, BlockPos{cell[0], cell[1], cell[2]});
  const void *type = nullptr;
  if (block && safeRead(static_cast<const char *>(block) + off::Block_blockType, &type, 8) && type)
    return reinterpret_cast<uintptr_t>(type) & 0x00FFFFFFFFFFFFFFULL;
  return 0;
}

// The BlockSource vtable slot of getChunk(ChunkPos), read out of BlockSource::getBlock's own code: the `ldr x8, [x8, #slot]`
// right before its first `blr x8`. 0 when that is not found.
unsigned chunkSlotOf(const void *getBlock) {
  uint32_t code[64];
  if (!safeRead(getBlock, code, sizeof(code))) return 0;
  return game::decodeChunkSlot(code, std::size(code));
}

// Whether the chunk holding block column (x, z) is loaded. getBlock reads air from an unloaded chunk, so this is the only
// way to tell it from real air.
bool chunkLoaded(void *source, unsigned slot, int x, int z) {
  void **vtable = nullptr;
  void *fn = nullptr;
  if (!safeRead(source, &vtable, 8) || !vtable || !safeRead(vtable + slot / sizeof(void *), &fn, 8) || !fn) return false;
  const int pos[2] = {x >> 4, z >> 4};
  return reinterpret_cast<void *(*)(void *, const int *)>(fn)(source, pos) != nullptr;
}

// Runs the capture job a few milliseconds per frame, on the render thread like every other world read.
void pumpCapture(const char *levelRenderer, const Vec3f &cam) {
  std::shared_ptr<CaptureJob> job;
  {
    std::lock_guard lock(gMu);
    job = gJob;
  }
  if (!job) return;
  const auto finish = [&](CaptureOutcome out) {
    {
      std::lock_guard lock(gMu);
      gJob.reset();
    }
    job->done(std::move(out));
  };
  void *source = blockSource(levelRenderer);
  if (!source || !gGetBlock) return finish({false, "The world is not ready", {}, {}});
  if (!job->started) {
    job->started = true;
    // Self-check, so a game update that moves the slot can't send us into the wrong function: the chunk the player stands
    // in must read as loaded, and a chunk a million blocks away as not.
    job->chunkSlot = chunkSlotOf(reinterpret_cast<const void *>(reinterpret_cast<uintptr_t>(gGetBlock) & 0x00FFFFFFFFFFFFFFULL));
    job->chunkCheck = job->chunkSlot && chunkLoaded(source, job->chunkSlot, static_cast<int>(std::floor(cam.x)), static_cast<int>(std::floor(cam.z))) &&
                      !chunkLoaded(source, job->chunkSlot, 1 << 24, 1 << 24);
    if (gLog) logMessage(*gLog, 'I', "Capture: chunk slot {:#x}, loaded-chunk check {}", job->chunkSlot, job->chunkCheck ? "works" : "FAILED");
  }
  const Capture::Reader read = [&](int x, int y, int z) {
    Capture::Cell cell;
    if (job->chunkCheck) {
      const uint64_t ckey = (static_cast<uint64_t>(static_cast<uint32_t>(x >> 4)) << 32) | static_cast<uint32_t>(z >> 4);
      auto [it, fresh] = job->chunkCache.try_emplace(ckey, false);
      if (fresh) it->second = chunkLoaded(source, job->chunkSlot, x, z);
      if (!it->second) return Capture::Cell{false, 0};
    }
    cell.block = reinterpret_cast<uintptr_t>(gGetBlock(source, BlockPos{x, y, z})) & 0x00FFFFFFFFFFFFFFULL;
    return cell;
  };
  const auto start = std::chrono::steady_clock::now();
  bool done = false;
  while (!done && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(3)) done = job->cap.step(read, 256);
  const int pct = static_cast<int>(job->cap.done() * 10 / job->cap.total()) * 10;
  if (pct != job->lastPct) {
    job->lastPct = pct;
    if (job->progress) job->progress(job->cap.done(), job->cap.total());
  }
  if (!done) return;
  if (!job->cap.missingChunks().empty()) {
    const auto [cx, cz] = *job->cap.missingChunks().begin();
    return finish({false, "Move closer: " + std::to_string(job->cap.missingChunks().size()) + " chunk(s) of the selection are not loaded, e.g. around X " +
                              std::to_string(cx * 16) + " Z " + std::to_string(cz * 16), {}, {}});
  }
  size_t unreadable = 0, incomplete = 0;
  bool noStates = false;
  CaptureOutcome out;
  out.ok = true;
  out.structure = job->cap.build([&](uintptr_t id) {
    BlockState bs;
    bs.states = nbt::makeCompound();
    const char *block = reinterpret_cast<const char *>(id);
    uintptr_t type = 0;
    safeRead(block + off::Block_blockType, &type, 8);
    bs.name = blockName(type & 0x00FFFFFFFFFFFFFFULL);
    if (bs.name.empty()) {
      ++unreadable;
      bs.name = "minecraft:air";
      return bs;
    }
    bool complete = false;
    if (!easyplace::statesOf(block, bs.states, &complete)) noStates = true;
    else if (!complete) {
      ++incomplete;
      if (gLog) logMessage(*gLog, 'I', "Capture: {} has states the state list does not name, saved without them", bs.name);
    }
    return bs;
  });
  if (!job->chunkCheck) out.note += "Could not tell unloaded chunks from air, so load the whole area first. ";
  if (unreadable) out.note += std::to_string(unreadable) + " block type(s) could not be named and became air. ";
  if (noStates) out.note += "Block states could not be read: blocks were saved with default states. ";
  else if (incomplete) out.note += std::to_string(incomplete) + " block type(s) lost some states. ";
  finish(std::move(out));
}

// The 12 edges of the box between the corners `a` and `b` (world units).
std::vector<Line> boxEdges(const Vec3f &a, const Vec3f &b) {
  std::vector<Line> lines;
  for (int axis = 0; axis < 3; ++axis) {
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    for (int i = 0; i < 4; ++i) {
      float lo[3] = {a.x, a.y, a.z}, hi[3] = {b.x, b.y, b.z};
      float p[3], q[3];
      p[axis] = lo[axis], q[axis] = hi[axis];
      p[u] = q[u] = i & 1 ? hi[u] : lo[u];
      p[v] = q[v] = i & 2 ? hi[v] : lo[v];
      lines.push_back({{p[0], p[1], p[2]}, {q[0], q[1], q[2]}});
    }
  }
  return lines;
}

// The selection: the box in orange, and each corner cell in its own colour (point 1 green, point 2 red).
void drawSelection(void *sc, void *tess, void *mat, const Vec3f &cam) {
  std::optional<std::array<int, 3>> p[2];
  {
    std::lock_guard lock(gMu);
    p[0] = gSelect[0], p[1] = gSelect[1];
  }
  const auto cell = [&](const std::array<int, 3> &c, const std::array<float, 4> &rgb, float grow) {
    drawLines(sc, tess, mat,
              boxEdges({c[0] - grow, c[1] - grow, c[2] - grow}, {c[0] + 1 + grow, c[1] + 1 + grow, c[2] + 1 + grow}), cam, rgb);
  };
  static constexpr std::array<float, 4> orange{1.0f, 0.6f, 0.1f, 1.0f}, green{0.3f, 1.0f, 0.3f, 1.0f}, red{1.0f, 0.3f, 0.3f, 1.0f};
  if (p[0] && p[1]) {
    const Box box = boxOf(*p[0], *p[1]);
    drawLines(sc, tess, mat,
              boxEdges({float(box.min[0]), float(box.min[1]), float(box.min[2])},
                       {float(box.max[0] + 1.0f), float(box.max[1] + 1.0f), float(box.max[2] + 1.0f)}), cam, orange);
  }
  if (p[0]) cell(*p[0], green, 0.01f);
  if (p[1]) cell(*p[1], red, 0.01f);
}

// Optional guide lines: chunk borders (cached per 16^3 subchunk) and structure boundary edges (cached per block cell).
void drawGuides(void *sc, void *tess, void *mat, const guides::Settings &gs, bool hasStructure,
                const std::array<int, 3> &origin, const std::array<int, 3> &size, const Vec3f &cam) {
  if (gs.chunkBorders) {
    static bool chunkValid = false;
    static std::array<int, 4> chunkKey{};
    static guides::ChunkBorderLines chunkLines;
    const std::array<int, 4> key{guides::chunkCoord(cam.x), guides::chunkCoord(cam.y), guides::chunkCoord(cam.z), gs.distance};
    if (!chunkValid || key != chunkKey) {
      chunkValid = true;
      chunkKey = key;
      chunkLines = guides::buildChunkBorders(cam, gs.distance);
    }
    static constexpr std::array<float, 4> kCurrent{1.0f, 0.92f, 0.15f, 0.95f};
    static constexpr std::array<float, 4> kPrimary{0.95f, 0.75f, 0.2f, 0.65f};
    static constexpr std::array<float, 4> kSubgrid{0.25f, 0.85f, 0.95f, 0.55f};
    if (!chunkLines.primary.empty()) drawLines(sc, tess, mat, chunkLines.primary, cam, kPrimary);
    if (!chunkLines.subgrid.empty()) drawLines(sc, tess, mat, chunkLines.subgrid, cam, kSubgrid);
    if (!chunkLines.current.empty()) drawLines(sc, tess, mat, chunkLines.current, cam, kCurrent);
  }
  if (gs.structureEdges && hasStructure) {
    struct EdgeKey {
      std::array<int, 3> origin{}, size{}, cell{};
      int distance = -1;
      bool operator==(const EdgeKey &) const = default;
    };
    static bool edgeValid = false;
    static EdgeKey edgeKey;
    static guides::StructureEdgeLines edgeLines;
    const std::array<int, 3> cell{static_cast<int>(std::floor(cam.x)), static_cast<int>(std::floor(cam.y)),
                                  static_cast<int>(std::floor(cam.z))};
    const EdgeKey key{origin, size, cell, gs.distance};
    if (!edgeValid || !(key == edgeKey)) {
      edgeValid = true;
      edgeKey = key;
      const Vec3f snapped{cell[0] + 0.5f, cell[1] + 0.5f, cell[2] + 0.5f};
      edgeLines = guides::buildStructureEdges(origin, size, snapped, gs.distance);
    }
    static constexpr std::array<float, 4> kGrid{0.2f, 0.95f, 0.55f, 0.5f};
    static constexpr std::array<float, 4> kEdge{0.2f, 0.95f, 0.55f, 1.0f};
    if (!edgeLines.grid.empty()) drawLines(sc, tess, mat, edgeLines.grid, cam, kGrid);
    if (!edgeLines.edges.empty()) drawLines(sc, tess, mat, edgeLines.edges, cam, kEdge);
  }
}

// Item counts of the local player's inventory about once a second, only while somebody listens, reported on a change.
void pollInventory(const char *levelRenderer) {
  static int64_t lastMs = 0;
  static std::map<std::string, size_t> last;
  static bool reported = false;
  static game::Retry retry(1000, 30000);
  std::function<void(const std::map<std::string, size_t> &)> listener;
  {
    std::lock_guard lock(gMu);
    listener = gInventoryListener;
  }
  if (!listener) {
    reported = false;
    return;
  }
  const int64_t now = game::steadyMs();
  if (now - lastMs < 1000 || !retry.due(now)) return;
  lastMs = now;
  std::map<std::string, size_t> items;
  if (!easyplace::inventoryCounts(levelRenderer, items)) return retry.failed(now);
  retry.succeeded();
  if (reported && items == last) return;
  last = items, reported = true;
  listener(items);
}

// The ghost cell under the crosshair, unless the world block the game hits is nearer along the ray (a real block
// in front of a ghost hides it).
bool hoveredGhost(const HologramMesh *mesh, bool aimed, Vec3f eye, Vec3f dir, int32_t hitType, const BlockPos &hitPos, std::array<int, 3> &cell) {
  if (!aimed) return false;
  std::shared_ptr<const Structure> structure;
  std::array<int, 3> origin;
  View view;
  {
    std::lock_guard lock(gMu);
    structure = gStructure, origin = gOrigin, view = gView;
  }
  float ghostEntry = 0.0f;
  if (!structure || !hoveredCell(*structure, origin, view, eye, dir, mesh, cell, &ghostEntry)) return false;
  if (hitType != 0) return true;
  float worldEntry = 0.0f;
  return rayBlockEntry(eye, dir, hitPos, worldEntry) && ghostEntry <= worldEntry + 1e-4f;
}

// Looks at the block under the crosshair and publishes what it is when that or the structure's wish for the cell
// changes. The world read happens every frame, the name and the listener call only on a change.
void updateLook(const char *levelRenderer, bool aimed, int32_t hitType, const BlockPos &pos, bool hovering,
                const std::array<int, 3> &ghost, bool extensionArm) {
  std::shared_ptr<const Structure> structure;
  std::array<int, 3> origin;
  View view;
  std::function<void(const LookInfo &)> listener;
  {
    std::lock_guard lock(gMu);
    if (!gLookListener) return;
    structure = gStructure, origin = gOrigin, view = gView, listener = gLookListener;
  }
  LookKey key;
  key.structure = structure;
  void *source = blockSource(levelRenderer);
  if (hovering && structure) {
    key.valid = true, key.ghost = true, key.cell = ghost, key.extensionArm = extensionArm;
    key.type = worldType(source, ghost);
    key.palette = expectedAt(*structure, origin, view, ghost);
  } else if (aimed && hitType == 0 && source) {
    const void *block = gGetBlock(source, pos);
    const void *type = nullptr;
    if (block && safeRead(static_cast<const char *>(block) + off::Block_blockType, &type, 8) && type) {
      key.valid = true;
      key.type = reinterpret_cast<uintptr_t>(type) & 0x00FFFFFFFFFFFFFFULL;
      if (structure) key.palette = expectedAt(*structure, origin, view, {pos.x, pos.y, pos.z});
    }
  }
  {
    std::lock_guard lock(gMu);
    if (key == gLookKey) return;
    gLookKey = key;
  }
  LookInfo info;
  if (key.extensionArm) {
    info.valid = true, info.name = kExtensionArmLabel;
  } else if (key.ghost) {
    if (key.palette >= 0) {
      const std::string &want = structure->palette[key.palette].name;
      const std::string world = key.type ? blockName(key.type) : std::string();
      const uintptr_t air = typeOf("minecraft:air");
      const bool isAir = world == "minecraft:air" || (air != 0 && key.type == air);
      const bool wrong = key.type != 0 && !isAir && typeOf(want) != familyOf(key.type);
      info.valid = true, info.inside = true, info.name = displayName(want);
      info.note = wrong ? "Wrong block: " + displayName(world) : "Not placed";
      if (gLog) logMessage(*gLog, 'I', "BE-Matica: WAILA ghost '{}' -> {}", want, info.note);
    }
  } else if (key.valid) {
    std::string id = blockName(key.type);
    if (id.empty() && structure)  // no name in the game's block: match the structure's names instead
      for (const auto &p : structure->palette)
        if (typeOf(p.name) == key.type) {
          id = p.name;
          break;
        }
    info.valid = true;
    info.name = id.empty() ? "Unknown block" : displayName(id);
    if (key.palette >= 0) {
      const std::string &want = structure->palette[key.palette].name;
      info.inside = true, info.match = typeOf(want) == familyOf(key.type), info.want = displayName(want);
    }
  }
  listener(info);
}

std::atomic<int64_t> gLastLevelFrameMs{0};

void renderLevelDetour(void *self, void *screenContext, void *frameRenderObject) {
  gLastLevelFrameMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed);
  // The game can enter the detour before hook() has stored the original on the install thread.
  RenderLevelFn orig;
  while (!(orig = gRenderLevelOrig.load(std::memory_order_acquire))) std::this_thread::yield();
  orig(self, screenContext, frameRenderObject);
  if (!self || !screenContext) return;
  // A capture and the inventory count don't depend on the hologram being shown.
  if (char *player = at<char *>(self, off::LevelRenderer_levelRendererPlayer)) {
    const Vec3f camera = at<Vec3f>(player, off::LevelRendererPlayer_cameraPos);
    if (finite(camera)) pumpCapture(static_cast<const char *>(self), camera);
  }
  pollInventory(static_cast<const char *>(self));
  if (cmdbuild::installed()) {
    if (void *level = levelOf(static_cast<const char *>(self))) {
      void *src = blockSource(static_cast<const char *>(self));
      const uintptr_t airType = (src && gGetBlock && gLookup && gRegistry) ? typeOf("minecraft:air") : 0;
      cmdbuild::tickOnRenderThread(level, [&](int x, int y, int z) {
        if (!src || !gGetBlock || !airType) return false;
        const BlockPos p{x, y, z};
        void *block = gGetBlock(src, p);
        uintptr_t bt = 0;
        return block && safeRead(static_cast<const char *>(block) + off::Block_blockType, &bt, sizeof(bt)) &&
               (bt & 0x00FFFFFFFFFFFFFFULL) == airType;
      });
    }
  }
  if (!gVisible.load(std::memory_order_relaxed)) return;

  void *tess = at<void *>(screenContext, off::ScreenContext_tessellator);
  char *lrp = at<char *>(self, off::LevelRenderer_levelRendererPlayer);
  if (!tess || !lrp) return;
  const Vec3f cam = at<Vec3f>(lrp, off::LevelRendererPlayer_cameraPos);
  if (!finite(cam)) return;

  std::shared_ptr<const HologramMesh> mesh;
  std::shared_ptr<const verify::Markers> markers;
  VerifySettings vs;
  guides::Settings gs;
  std::array<int, 3> structOrigin{}, structSize{};
  bool hasStructBox = false;
  std::function<void(std::array<int, 3>)> originListener;
  {
    std::lock_guard lock(gMu);
    gCamera = cam;
    gHaveCamera = true;
    if (gPlaceAtPlayer.exchange(false)) {
      // The camera sits at eye height (1.62 blocks above the feet).
      gOrigin = {static_cast<int>(std::floor(cam.x)), static_cast<int>(std::floor(cam.y - 1.62f)),
                 static_cast<int>(std::floor(cam.z))};
      gPlaced.clear(), gDry.clear(), gMarks.clear();
      gFullCheck = true;
      rebuildLocked();
    }
    if (gMesh && gMesh->textured != textured::atlasWanted()) rebuildLocked();  // setting changed or atlas became ready
    mesh = gMesh;
    markers = gMarkMesh, vs = gVerify, gs = gGuides;
    if (gStructure) {
      hasStructBox = true;
      structOrigin = gOrigin;
      structSize = viewSize(*gStructure, gView);
    }
    if (gStructure && gOriginListener && (!gOriginReported || gOrigin != gReportedOrigin)) {
      gReportedOrigin = gOrigin, gOriginReported = true;
      originListener = gOriginListener;
    }
  }
  if (originListener) originListener(gReportedOrigin);
  Vec3f eye, dir;
  int32_t hitType = -1;
  BlockPos hitPos{};
  const bool aimed = aimRay(static_cast<const char *>(self), eye, dir, hitType, hitPos);
  if (aimed && hitType == 0) {
    std::lock_guard lock(gMu);
    gHaveLook = true, gLookCell = {hitPos.x, hitPos.y, hitPos.z};
  }
  std::array<int, 3> ghost{};
  const bool hovering = hoveredGhost(mesh.get(), aimed, eye, dir, hitType, hitPos, ghost);
  updateLook(static_cast<const char *>(self), aimed, hitType, hitPos, hovering, ghost, mesh && mesh->extensionArms.contains(packWorld(ghost[0], ghost[1], ghost[2])));
  static const auto kNoMesh = std::make_shared<const HologramMesh>();
  if (!mesh && (gSelecting.load(std::memory_order_relaxed) || gs.chunkBorders)) mesh = kNoMesh;
  if (!mesh) return;

  // Materials are owned by the game; a MaterialPtr is "set" when its first word is non-null.
  void *faceMat = lrp + off::LevelRendererPlayer_selectionOverlayMat;
  void *lineMat = lrp + off::LevelRendererPlayer_selectionBoxMat;
  const bool haveFace = at<void *>(faceMat, 0) != nullptr, haveLine = at<void *>(lineMat, 0) != nullptr;
  logFirstFrame(screenContext, lrp, cam, faceMat, lineMat);
  if (!haveFace && !haveLine) return;

  // Leave the game's tint and tessellator offset exactly as we found them. The tint offset is unconfirmed
  // for this game version, so it is only touched when what it points at looks like a colour.
  float *tintColor = at<float *>(screenContext, off::ScreenContext_colorHolder);
  if (tintColor && !looksLikeColor(tintColor)) tintColor = nullptr;
  float savedTint[4]{};
  if (tintColor) {
    std::memcpy(savedTint, tintColor, sizeof(savedTint));
    std::fill(tintColor, tintColor + 4, 1.0f);
  }
  float *tessOffset = reinterpret_cast<float *>(static_cast<char *>(tess) + off::Tessellator_postTransformOffset);
  float savedOffset[3];
  std::memcpy(savedOffset, tessOffset, sizeof(savedOffset));

  // Textured faces from our atlas. The game's own outline draw goes first: its shader holds this frame's view-projection.
  bool drewAtlas = false, outlineDrawn = false;
  const char *why = "using";
  if (!textured::atlasWanted()) why = "skipped: setting off or atlas not ready";
  else if (!haveLine) why = "skipped: no outline material";
  else if (!mesh->textured) why = "skipped: mesh has no texture coordinates";
  else {
    textured::snapshotViewProjections();
    drawLines(screenContext, tess, lineMat, mesh->lines, cam);
    outlineDrawn = true;
    float viewProj[16];
    std::array<int, 3> origin;
    {
      std::lock_guard lock(gMu);
      origin = gOrigin;
    }
    if (!textured::captureViewProjection(viewProj)) why = "skipped: no WORLDVIEWPROJ matrix found in the game's shader";
    else if (!(drewAtlas = textured::drawAtlas(*mesh, origin, cam, gAlpha.load(std::memory_order_relaxed), viewProj)))
      why = "skipped: GL draw failed";
  }
  static const char *lastWhy = nullptr;
  if (why != lastWhy) {  // log each change of decision once
    lastWhy = why;
    androidInfo("BE-Matica: Atlas GL path: %s", why);
  }
  // The game's own block models near the camera (BlockTessellator). Also when our GL path cannot draw: on 1.26
  // (RenderDragon) this hook has no GL context, so the atlas path never draws there.
  static NativeCoverage coverage;  // render thread, reused across frames
  bool drewNative = false;
  if (!drewAtlas && textured::enabled() && !(mesh->blocks.empty() && mesh->parts.empty() && mesh->models.empty())) {
    std::shared_ptr<const Structure> structure;
    View view;
    {
      std::lock_guard lock(gMu);
      structure = gStructure, view = gView;
    }
    if (structure)
      drewNative = textured::draw(screenContext, tess, static_cast<const char *>(self), lrp, *mesh, *structure, view, cam, coverage,
                                  gAlpha.load(std::memory_order_relaxed));
  }
  const auto drawDeadline = std::chrono::steady_clock::now() + std::chrono::microseconds(kMaxDrawUs);
  // Only faces actually drawn this frame are exempt from the nearest-first box pass.
  const NativeCoverage *native = drewNative ? &coverage : nullptr;
  const bool drawFill = haveFace && !drewAtlas && !mesh->quads.empty() &&
                        (textured::enabled() || gFill.load(std::memory_order_relaxed));
  const bool drawBlockOutlines = haveLine && gOutlines.load(std::memory_order_relaxed) && !mesh->blockLines.empty();
  static std::vector<uint32_t> quadSecs, lineSecs;  // render thread only, reused across frames
  if ((drawFill || drawBlockOutlines) && !mesh->sections.empty()) {
    selectVisibleSections(mesh->sections, cam, kQuadDrawRadius, kLineDrawRadius, drawFill ? kMaxDrawQuads : 0,
                          drawBlockOutlines ? kMaxDrawLines : 0, quadSecs, lineSecs, native);
  }
  if (drawFill) {
    const float alpha = gAlpha.load(std::memory_order_relaxed);
    if (!mesh->sections.empty()) drawSectionQuads(screenContext, tess, faceMat, *mesh, quadSecs, cam, alpha, drawDeadline, native);
    else drawQuads(screenContext, tess, faceMat, mesh->quads, cam, alpha, kMaxDrawQuads, drawDeadline);
  }
  if (haveLine) {
    if (!outlineDrawn && !mesh->lines.empty()) {
      if (gs.structureEdges && hasStructBox) {
        // Structure edge guides replace the default 12-edge outer box; keep any layer-slice outline (indices 12..).
        if (mesh->lines.size() > 12) {
          static std::vector<Line> layerLines;
          layerLines.assign(mesh->lines.begin() + 12, mesh->lines.end());
          drawLines(screenContext, tess, lineMat, layerLines, cam);
        }
      } else {
        drawLines(screenContext, tess, lineMat, mesh->lines, cam);
      }
    }
    if (drawBlockOutlines) {
      if (!mesh->sections.empty())
        drawSectionLines(screenContext, tess, lineMat, *mesh, lineSecs, cam, {0.3f, 0.75f, 1.0f, 1.0f}, drawDeadline);
      else
        drawLines(screenContext, tess, lineMat, mesh->blockLines, cam, {0.3f, 0.75f, 1.0f, 1.0f}, kMaxDrawLines, drawDeadline);
    }
    if (gs.any()) drawGuides(screenContext, tess, lineMat, gs, hasStructBox, structOrigin, structSize, cam);
    if (gSelecting.load(std::memory_order_relaxed)) drawSelection(screenContext, tess, lineMat, cam);
  }
  if (markers) {
    if (haveFace && vs.fillOpacity > 0) drawQuads(screenContext, tess, faceMat, markers->quads, cam, vs.fillOpacity / 100.0f);
    if (haveLine && vs.outlineOpacity > 0)
      for (verify::Cell kind : {verify::Cell::WrongType, verify::Cell::WrongState, verify::Cell::Extra}) {
        const auto c = verify::markerColor(kind);
        drawLines(screenContext, tess, lineMat, markers->lines[verify::markerSlot(kind)], cam, {c[0], c[1], c[2], vs.outlineOpacity / 100.0f});
      }
  }
  {
    std::shared_ptr<const Structure> structure;
    {
      std::lock_guard lock(gMu);
      structure = gStructure;
    }
    if (structure) refreshPlaced(static_cast<const char *>(self), *structure);
  }
  if (haveFace) {
    if (aimed && (dir.x != 0 || dir.z != 0)) {
      std::lock_guard lock(gMu);
      gForward = std::fabs(dir.x) > std::fabs(dir.z) ? std::array<int, 2>{dir.x > 0 ? 1 : -1, 0}
                                                     : std::array<int, 2>{0, dir.z > 0 ? 1 : -1};
    }
    for (const auto key : mesh->extensionArms) {
      const auto arm = unpackWorld(key);
      if (!hovering || arm != ghost) drawHover(screenContext, tess, faceMat, arm, cam);
    }
    if (hovering) drawHover(screenContext, tess, faceMat, ghost, cam);
  }

  std::memcpy(tessOffset, savedOffset, sizeof(savedOffset));
  if (tintColor) std::memcpy(tintColor, savedTint, sizeof(savedTint));
}

}  // namespace

namespace {
bool install(pl::log::Logger &log, std::string &error) {
  gLog = &log;
  struct Want {
    const char *name, *sig;
    void **out;
    bool optional = false;       // the hologram still works without it
    const char *tail = nullptr;  // verified unique tail starting at +tailOffset (1.26.70.3), used if another mod hooked the prologue
    uintptr_t tailOffset = 16;
  };
  // Verified unique +16 tails on MC 1.26.70.3 when the game.hpp signature minus its first 16 bytes is too short to be unique.
  constexpr const char *kTessBeginTail =
      "FD 03 00 91 08 60 4A 39 09 54 49 39 08 01 09 2A 28 0E 00 35 F3 03 00 AA";
  constexpr const char *kTessColorTail =
      "21 08 24 1E 42 08 24 1E 63 08 24 1E 08 00 38 1E 29 00 38 1E 4A 00 38 1E 6B 00 38 1E EC 02 00 37";
  constexpr const char *kTessVertexTail =
      "FC 6F 06 A9 FA 67 07 A9 F8 5F 08 A9 F6 57 09 A9 F4 4F 0A A9 FD 43 01 91 5B D0 3B D5 68 17 40 F9 E8 17 00 F9";
  constexpr const char *kBlockLookupTail =
      "FF 03 07 D1 FD 7B 17 A9 FC C3 00 F9 F8 5F 19 A9 F6 57 1A A9 F4 4F 1B A9 FD C3 05 91 58 D0 3B D5 F3 03 00 AA E0 43 00 91";
  void *renderLevel = nullptr;
  const Want wants[] = {
      {"LevelHitResult", sig::LevelHitResult, &gLevel.function, true, "", 0},  // 8-byte leaf; no prologue fallback
      {"BlockSourceSetBlock", sig::BlockSourceSetBlock, &gSource.function, true},
      {"RenderLevel", sig::RenderLevel, &renderLevel, false, sig::RenderLevelTail, sig::RenderLevelTailOffset},
      {"TessellatorBegin", sig::TessellatorBegin, reinterpret_cast<void **>(&gBegin), false, kTessBeginTail, 16},
      {"TessellatorColor", sig::TessellatorColor, reinterpret_cast<void **>(&gColor), false, kTessColorTail, 16},
      {"TessellatorVertex", sig::TessellatorVertex, reinterpret_cast<void **>(&gVertex), false, kTessVertexTail, 16},
      {"RenderMeshImmediately", sig::RenderMeshImmediately, reinterpret_cast<void **>(&gRenderMesh)},
      {"BlockSourceGetBlock", sig::BlockSourceGetBlock, reinterpret_cast<void **>(&gGetBlock)},
      {"BlockRegistry", sig::BlockRegistry, reinterpret_cast<void **>(&gRegistry), false, "", 0},
      {"BlockLookupByName", sig::BlockLookupByName, reinterpret_cast<void **>(&gLookup), false, kBlockLookupTail, 16},
  };
  // Per-signature resolution avoids receiving a preloader-owned STL container across the DSO boundary.
  std::vector<SigTarget> targets;
  targets.reserve(std::size(wants));
  for (const auto &w : wants) targets.push_back({w.name, w.sig, w.tail, w.tailOffset});
  std::vector<std::string> fellBack;
  auto found = resolveWithPrologueFallback(
      targets, [](std::string_view sig) { return pl::memory::resolveSignature(sig, "libminecraftpe.so"); }, &fellBack);
  for (const std::string &name : fellBack)
    logMessage(log, 'I', "BE-Matica: {} was already hooked by another mod, resolved via prologue-free tail", name);
  // BlockRegistry sits 12 bytes before BlockLookupByName and its signature overlaps BlockLookupByName's prologue.
  if (!found[sig::BlockRegistry] && found[sig::BlockLookupByName] > 12) {
    uint32_t insns[3]{};
    const uintptr_t cand = found[sig::BlockLookupByName] - 12;
    if (safeRead(reinterpret_cast<const void *>(cand), insns, sizeof(insns)) && looksLikeAdrpAddRet(insns)) {
      found[sig::BlockRegistry] = cand;
      logMessage(log, 'I', "BE-Matica: BlockRegistry recovered at BlockLookupByName - 12");
    }
  }
  for (const auto &w : wants) {
    const auto it = found.find(w.sig);
    const uintptr_t addr = it == found.end() ? 0 : it->second;
    if (!addr && w.optional) {
      logMessage(log, 'W', "BE-Matica: {} not found on this game version, going on without it", w.name);
      continue;
    }
    if (!addr) {
      error = std::string("game function not found: ") + w.name;
      return false;
    }
    *w.out = reinterpret_cast<void *>(addr);
    logMessage(log, 'I', "BE-Matica: {} at {:#x}", w.name, addr);
  }
  gSourceGet.function = reinterpret_cast<void *>(gGetBlock);
  if (pl::memory::hook(renderLevel, reinterpret_cast<void *>(&renderLevelDetour), reinterpret_cast<void **>(&gRenderLevelOrig)) != 0) {
    error = "could not hook world rendering";
    return false;
  }
  gRenderLevelTarget = renderLevel;
  textured::install(log, gVertex, gColor);  // optional: the box hologram works without it
  return true;
}
}  // namespace

void installAsync(pl::log::Logger &log, std::function<void(bool, const std::string &)> done) {
  std::thread([&log, done = std::move(done)] {
    std::string error;
    const bool ok = install(log, error);
    done(ok, error);
  }).detach();
}

void uninstall() {
  textured::uninstall();
  if (gRenderLevelTarget) pl::memory::unhook(gRenderLevelTarget, reinterpret_cast<void *>(&renderLevelDetour));
  gRenderLevelTarget = nullptr;
}

void show(std::shared_ptr<const Structure> s, bool atPlayer) {
  std::lock_guard lock(gMu);
  gPlaced.clear(), gDry.clear(), gMarks.clear();
  gFullCheck = true;
  gStructure = std::move(s);
  rebuildLocked();
  if (atPlayer) gPlaceAtPlayer = true;
}

void moveToPlayer() { gPlaceAtPlayer = true; }

void setOrigin(std::array<int, 3> origin) {
  std::lock_guard lock(gMu);
  gPlaceAtPlayer = false;
  gPlaced.clear(), gDry.clear(), gMarks.clear();
  gFullCheck = true;
  gOrigin = origin;
  rebuildLocked();
}

void setOriginListener(std::function<void(std::array<int, 3>)> listener) {
  std::lock_guard lock(gMu);
  gOriginListener = std::move(listener);
  gOriginReported = false;
}

Snapshot snapshot() {
  std::lock_guard lock(gMu);
  if (!gVisible) return {};
  return {gStructure, gOrigin, gView, gCamera, gHaveCamera};
}

void nudge(int dx, int dy, int dz) {
  std::lock_guard lock(gMu);
  gPlaced.clear(), gDry.clear(), gMarks.clear();
  gFullCheck = true;
  gOrigin[0] += dx, gOrigin[1] += dy, gOrigin[2] += dz;
  rebuildLocked();
}

void nudgeView(int forward, int right) {
  std::lock_guard lock(gMu);
  const auto [fx, fz] = gForward;
  // Right of the facing direction: facing south (+Z) the right hand points west (-X).
  const int dx = forward * fx - right * fz, dz = forward * fz + right * fx;
  gPlaced.clear(), gDry.clear(), gMarks.clear();
  gFullCheck = true;
  gOrigin[0] += dx, gOrigin[2] += dz;
  rebuildLocked();
}

void setView(const View &view) {
  std::lock_guard lock(gMu);
  gPlaced.clear(), gDry.clear(), gMarks.clear();
  gFullCheck = true;
  gView = view;
  rebuildLocked();
}
void setVisible(bool visible) { gVisible = visible; }
void setOpacity(float alpha) { gAlpha = std::clamp(alpha, 0.05f, 1.0f); }
void setOutlines(bool on) {
  const bool was = gOutlines.exchange(on);
  if (on && !was) {
    std::lock_guard lock(gMu);
    if (gStructure && (!gMesh || !gMesh->hasOutlines)) rebuildLocked();
  }
}
void setFill(bool on) { gFill = on; }
void setGuides(const guides::Settings &guides) {
  std::lock_guard lock(gMu);
  gGuides = guides;
  gGuides.distance = guides::clampDistance(gGuides.distance);
}
void setVerify(const VerifySettings &v) {
  std::lock_guard lock(gMu);
  const bool remesh = v.on != gVerify.on || v.wrongBlock != gVerify.wrongBlock || v.wrongOrientation != gVerify.wrongOrientation ||
                      v.extra != gVerify.extra;
  gVerify = v;
  if (remesh && gStructure) rebuildLocked();
}
void setVerifyListener(std::function<void(const verify::Counts &, size_t)> listener) {
  std::lock_guard lock(gMu);
  gVerifyListener = std::move(listener);
}
void setProgressListener(std::function<void(size_t, size_t)> listener) {
  std::lock_guard lock(gMu);
  gProgress = std::move(listener);
}
void setLookListener(std::function<void(const LookInfo &)> listener) {
  std::lock_guard lock(gMu);
  gLookListener = std::move(listener);
  gLookKey = {};
}
void checkPlaced(int x, int y, int z) {
  std::lock_guard lock(gMu);
  gPending.push_back(packWorld(x, y, z));
}

std::unordered_set<uint64_t> placedCells() {
  std::lock_guard lock(gMu);
  return gPlaced;
}

void setInventoryListener(std::function<void(const std::map<std::string, size_t> &)> listener) {
  std::lock_guard lock(gMu);
  gInventoryListener = std::move(listener);
}

void setSelection(const std::optional<std::array<int, 3>> &p1, const std::optional<std::array<int, 3>> &p2) {
  std::lock_guard lock(gMu);
  gSelect[0] = p1, gSelect[1] = p2;
  gSelecting = p1.has_value() || p2.has_value();
}

bool playerCell(std::array<int, 3> &cell) {
  std::lock_guard lock(gMu);
  if (!gHaveCamera) return false;
  // The camera sits 1.62 blocks above the feet; the nudge keeps float error from rounding down a block when standing.
  cell = {static_cast<int>(std::floor(gCamera.x)), static_cast<int>(std::floor(gCamera.y - 1.62f + 0.01f)),
          static_cast<int>(std::floor(gCamera.z))};
  return true;
}

bool lookedCell(std::array<int, 3> &cell) {
  std::lock_guard lock(gMu);
  if (gHaveLook) cell = gLookCell;
  return gHaveLook;
}

bool startCapture(const Box &box, std::function<void(size_t, size_t)> progress, std::function<void(CaptureOutcome &&)> done) {
  std::lock_guard lock(gMu);
  if (gJob || !gGetBlock) return false;
  gJob = std::make_shared<CaptureJob>(CaptureJob{Capture(box), std::move(progress), std::move(done)});
  return true;
}

bool installed() { return gRenderLevelOrig.load(std::memory_order_acquire) != nullptr; }

bool inWorld() {
  const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  return now - gLastLevelFrameMs.load(std::memory_order_relaxed) < 500;
}

}  // namespace bematica::hologram
