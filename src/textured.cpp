#include "textured.hpp"

#include "atlas.hpp"
#include "model_pixels.hpp"
#include "easyplace.hpp"
#include "game.hpp"
#include "game_identity.hpp"
#include "glquads.hpp"
#include "zipfile.hpp"

#include "session_log.hpp"
#include <pl/memory/Signature.hpp>

#include <sys/uio.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <chrono>
#include <map>
#include <mutex>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Positioning: retained section meshes placed by translating the world matrix (drawCached). If its helpers are not
// found, the game's own block model is tessellated every frame camera-relative for the nearest few blocks instead.
// Everything the game owns (ClientInstance, BlockTessellator, materials, atlas) is read through fault-safe reads;
// any failure makes draw() return false and the caller keeps drawing boxes.
namespace bematica::textured {
namespace {

using namespace game;

constexpr bool kAllowed = true;
constexpr float kRadius = 8.0f;           // blocks around the camera drawn with real textures
constexpr size_t kMaxBlocksPerFrame = 384;
constexpr size_t kBatch = 128;

std::atomic_bool gEnabled{false};
std::atomic_bool gReady{false};
Vertex gVertex = nullptr;
Color gColor = nullptr;
TessBeginFn gBegin = nullptr;
RenderMeshFn gRenderMesh = nullptr;
// renderMeshImmediately(ScreenContext&, Tessellator&, MaterialPtr const&, <texture for slot 0>, <extra variant>)
// (26.60.4 0xb76a204): the overload whose texture reaches the material's texture slot 0 (via 0x117ae714). The plain
// one above passes an empty texture list, so block materials draw white.
using RenderMeshTexFn = void (*)(void *screenContext, void *tess, void *material, const void *texture0, void *extra);
RenderMeshTexFn gRenderMeshTex = nullptr;
AppendBlockFn gAppend = nullptr;
BlockRegistryFn gRegistry = nullptr;
BlockLookupFn gLookup = nullptr;
WorldBlockTessellatorFn gWorldTess = nullptr;  // the four world functions are all set or all null
PrepareBlockTessellatorFn gPrepare = nullptr;
TessellateInWorldFn gTessInWorld = nullptr;
BlockRenderLayerFn gRenderLayer = nullptr;
struct TextureHolder { unsigned char bytes[0x30]; };
using TextureWrapFn = TextureHolder (*)(uint64_t resource, bool flag, const void *variant);
TextureWrapFn gWrap = nullptr;

// Retained meshes (approach learned by studying LHolo's 26.60 Android build, by MarmieQi, GPL-3.0,
// https://github.com/MarmieQi/LHolo): each 16^3 section of the hologram is tessellated once into a game mce::Mesh with
// section-relative positions. Each frame the top of the world matrix stack (ScreenContext+0x18) is translated to the section, the mesh
// drawn, and the matrix put back. The 5 helper pointers are extracted structurally from the slot-0 renderMeshImmediately
// BL sequence and cross-checked against the TessellatorEnd and MeshDtor signatures.
struct alignas(16) MeshBuf {
  unsigned char bytes[0x280];
};
using TessBusyFn = bool (*)(void *tess);
using TessEndFn = MeshBuf (*)(void *tess, int mode, const char *name, int nameLen, int flag);  // Mesh returned via x8
using MeshRenderFn = void (*)(void *mesh, void *screenContextPlus10, void *material, const void *texture0, int start, int count,
                              void *extra, void *unused);
using MeshDtorFn = void (*)(void *mesh);
using TessClearFn = void (*)(void *tess);
TessBusyFn gTessBusy = nullptr;
TessEndFn gTessEnd = nullptr;
MeshRenderFn gMeshRender = nullptr;
MeshDtorFn gMeshDtor = nullptr;
TessClearFn gTessClear = nullptr;

constexpr int kSection = 16;
constexpr float kCachedRadius = 192.0f;    // section centres farther than this are not drawn
constexpr size_t kMaxCachedBlocks = 200000;  // blocks kept as game meshes (24 vertices each); the farthest ones stay boxes
constexpr size_t kBuildsPerFrame = 2;      // sections tessellated per frame (the rest wait for the next frames)
constexpr auto kBuildBudget = std::chrono::microseconds(4000);
using Clock = std::chrono::steady_clock;
constexpr unsigned ScreenContext_worldMatrixStack = 0x18;  // MatrixStack*: std::deque<Matrix> map +0x50, start +0x68, size +0x70

uintptr_t untag(const void *p) { return reinterpret_cast<uintptr_t>(p) & 0x00FFFFFFFFFFFFFFULL; }

// Copies memory that may not be mapped: a bad address fails instead of crashing.
bool safeRead(const void *src, void *dst, size_t n) {
  iovec local{dst, n}, remote{reinterpret_cast<void *>(untag(src)), n};
  return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(n);
}

template <typename T> bool readPtr(const void *base, unsigned offset, T *&out) {
  void *p = nullptr;
  if (!safeRead(static_cast<const char *>(base) + offset, &p, sizeof(p)) || !p) return false;
  out = static_cast<T *>(p);
  return true;
}

// The default state of a block type: the pointer field whose Block points back at the type.
const void *defaultBlock(const void *type) {
  for (unsigned o = 0; o < 0x400; o += 8) {
    const void *p = nullptr, *back = nullptr;
    if (!safeRead(static_cast<const char *>(type) + o, &p, 8) || !p) continue;
    if (!safeRead(static_cast<const char *>(p) + off::Block_blockType, &back, 8)) continue;
    if (untag(back) == untag(type)) return p;
  }
  return nullptr;
}

// Only touched on the render thread.
const void *blockFor(const std::string &name) {
  static std::unordered_map<std::string, const void *> cache;
  if (auto it = cache.find(name); it != cache.end()) return it->second;
  const HashedString hs(name);
  const void *type = gLookup(gRegistry(), &hs);
  const void *block = type ? defaultBlock(type) : nullptr;
  androidInfo("BE-Matica: Textured block '%s' -> %s", name.c_str(), block ? "model found" : "not found (drawn as box)");
  cache.emplace(name, block);
  return block;
}

bool gUsedFallback = false;  // render thread: a section drew a block without its states and must be rebuilt later

// The block with the structure's states (stairs facing, slab half...), turned with the view. Render thread only.
const void *blockFor(const BlockState &bs, const View &view) {
  static std::unordered_map<std::string, const void *> cache;
  std::string key = bs.name + '|' + std::to_string(view.rotation) + (view.mirror ? "m" : "");
  for (size_t i = 0; i < bs.states.keys.size() && i < bs.states.items.size(); ++i) {
    const nbt::Tag &t = bs.states.items[i];
    key += '|' + bs.states.keys[i] + '=' + (t.type == nbt::Type::String ? t.s : std::to_string(t.i));
  }
  if (auto it = cache.find(key); it != cache.end()) return it->second;
  const void *block = easyplace::blockWithStates(bs, view);
  if (!block) {  // Easy Place's lookups not installed (yet): default state, not cached
    const void *fallback = blockFor(bs.name);
    if (fallback) gUsedFallback = true;  // unknown block: no later lookup can help, so don't ask for a rebuild
    return fallback;
  }
  cache.emplace(std::move(key), block);
  return block;
}

// Owned copy of the block atlas (LevelRenderer+0x1b8) made by the game's own variant copy, so the refcount is right.
// Keep the returned owning variant alive for the render session.
struct Atlas {
  char *holder = nullptr;
  uint64_t source = 0;  // first word of the atlas object the copy was made from, to notice a resource reload
};
std::map<unsigned, Atlas> gAtlases;  // TEMPORARY: one owned copy per LevelRenderer texture slot tried

char *atlasTexture(const char *levelRenderer, unsigned slot = off::LevelRenderer_atlasTexture) {
  Atlas &gAtlas = gAtlases[slot];
  const char *atlasObj = levelRenderer + slot;
  uint64_t w[2]{};
  uint64_t probe = 0;
  if (!safeRead(atlasObj, w, sizeof(w)) || !w[0] || !w[1] || !safeRead(reinterpret_cast<void *>(w[0]), &probe, 8)) return nullptr;
  if (gAtlas.holder && gAtlas.source == w[0]) return gAtlas.holder + 0x10;
  alignas(16) unsigned char alias[0x20]{};  // non-owning TexturePtr alias (index 1); only read by the game's copy
  const uint64_t objAddr = reinterpret_cast<uint64_t>(atlasObj);
  std::memcpy(alias, &objAddr, 8);
  const uint32_t index = 1;
  std::memcpy(alias + 0x18, &index, 4);
  char *holder = static_cast<char *>(std::aligned_alloc(16, 0x40));
  if (!holder) return nullptr;
  std::memset(holder, 0, 0x40);
  *reinterpret_cast<TextureHolder *>(holder) = gWrap(0, false, alias);
  uint32_t got = 0;
  std::memcpy(&got, holder + 0x28, 4);
  if (got != 1) {  // the copy did not produce a TexturePtr variant: do not use it
    androidInfo("BE-Matica: Textured atlas copy failed (variant index %u)", got);
    std::free(holder);
    return nullptr;
  }
  gAtlas = {holder, w[0]};
  androidInfo("BE-Matica: Textured atlas found at LevelRenderer+%#x (texture %#llx), owned copy %p", slot,
       static_cast<unsigned long long>(w[0]), static_cast<void *>(holder));
  return holder + 0x10;
}

std::mutex gAtlasMu;
std::shared_ptr<const TextureAtlas> gAtlasData;
std::filesystem::path gCacheDir;
std::atomic_bool gPrepareStarted{false};

// Loads the cached atlas, or builds it from the game's own apk (found through /proc/self/maps) and caches it.
void prepareAtlas(std::filesystem::path cacheDir) {
  const auto t0 = std::chrono::steady_clock::now();
  const auto ms = [&] { return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()); };
  const std::vector<std::string> apks = gameArchiveCandidates();
  const std::string cacheFile = (cacheDir / "atlas.bin").string();
  std::map<std::string, std::vector<std::string>> byFolder;  // one install = one folder holding the apk and its splits
  for (const std::string &apk : apks) byFolder[std::filesystem::path(apk).parent_path().string()].push_back(apk);
  for (const auto &[folder, group] : byFolder) {
    const std::string stamp = archiveStamp(group);
    auto atlas = std::make_shared<TextureAtlas>();
    if (loadAtlas(cacheFile, stamp, *atlas)) {
      androidInfo("BE-Matica: Atlas loaded from cache %s (%dx%d, %zu textures, %zu blocks) in %lld ms", cacheFile.c_str(), atlas->width,
           atlas->height, atlas->tiles.size(), atlas->blocks.size(), ms());
      std::lock_guard lock(gAtlasMu);
      gAtlasData = std::move(atlas);
      return;
    }
    ResourcePack pack;
    std::string error;
    if (!pack.open(group, error) || !buildAtlas(pack, stamp, *atlas, error)) {
      androidInfo("BE-Matica: Atlas not built from %zu archive(s) in %s: %s", group.size(), folder.c_str(), error.c_str());
      continue;
    }
    std::error_code ec;
    std::filesystem::create_directories(cacheDir, ec);
    androidInfo("BE-Matica: Atlas built from %zu archive(s) in %s (%dx%d, %zu textures, %zu blocks) in %lld ms%s%s, cache %s", group.size(),
         folder.c_str(), atlas->width, atlas->height, atlas->tiles.size(), atlas->blocks.size(), ms(), error.empty() ? "" : "; note: ",
         error.c_str(), saveAtlas(*atlas, cacheFile) ? "written" : "NOT written");
    std::lock_guard lock(gAtlasMu);
    gAtlasData = std::move(atlas);
    return;
  }
  androidInfo("BE-Matica: Atlas unavailable: no readable game apk among %zu candidate(s)", apks.size());
}

EmptyModels gEmptyModels;  // render thread only

// Palette entries resolved to game blocks for the current structure and view. Render thread only.
struct PaletteBlocks {
  std::vector<const void *> block;
  std::vector<uint8_t> known, drawn;  // drawn: the model has produced vertices at least once
  bool stale = false;                 // resolved before the state lookups were ready

  void reset(size_t n) { block.assign(n, nullptr), known.assign(n, 0), drawn.assign(n, 0), stale = false; }
  const void *get(const Structure &s, const View &view, int32_t p) {
    if (known[p]) return block[p];
    const bool used = std::exchange(gUsedFallback, false);
    block[p] = blockFor(s.palette[p], view);
    stale |= gUsedFallback;
    gUsedFallback |= used;
    known[p] = 1;
    return block[p];
  }
} gPalette;

struct Section {
  std::array<int, 3> origin{};
  std::vector<BlockCell> cells;
  // Store cell indices because exposed face ranges may change on regroup even when the model is reusable.
  std::vector<uint32_t> emitted;
  bool retry = false;
  int retries = 0;
  Clock::time_point retryAt{};
  uint64_t hash = 0;       // contents the mesh was built from
  uint64_t wantHash = 0;   // contents now
  // A deadline can split a dense section. Never leave the game's tessellator open between frames.
  struct Part {
    MeshBuf *mesh;
    bool packModel;
  };
  std::vector<Part> parts;
  uint32_t nextCell = 0;
  bool built = false;
};
std::map<std::array<int, 3>, Section> gSections;  // render thread only
uint64_t gSectionsGeneration = 0;
const Structure *gSectionsStructure = nullptr;
View gSectionsView;
bool gHaveSectionsView = false;
float gGhostAlpha = 1.0f;  // baked into every vertex colour; render thread only

// The ghost's opacity for the vertices [from, to) just tessellated. The shader tint alone left them solid.
void setVertexAlpha(void *tess, size_t from, size_t to, bool water) {
  uint32_t *begin = nullptr, *end = nullptr;
  std::memcpy(&begin, static_cast<char *>(tess) + off::Tessellator_colors, 8);
  std::memcpy(&end, static_cast<char *>(tess) + off::Tessellator_colors + 8, 8);
  if (!begin || end <= begin) return;
  for (size_t i = from; i < std::min(to, static_cast<size_t>(end - begin)); ++i)
    begin[i] = withAlpha(water ? tintWater(begin[i]) : begin[i], gGhostAlpha);
}

void freeMesh(Section &sec) {
  for (auto part : sec.parts) {
    gMeshDtor(part.mesh);
    delete part.mesh;
  }
  sec.parts.clear();
}

// Unbudgeted on purpose: a split regroup blanks every native model and can restart forever while blocks are placed.
void regroup(const HologramMesh &mesh, const Structure &s, const View &view) {
  gPalette.reset(s.palette.size());
  if (gSectionsStructure != &s || (mesh.blocks.empty() && mesh.parts.empty() && mesh.models.empty())) {
    for (auto &[k, sec] : gSections) freeMesh(sec);
    gSections.clear();
  }
  gSectionsGeneration = mesh.generation;
  gSectionsStructure = &s;
  gSectionsView = view;
  gHaveSectionsView = true;
  for (auto &[k, sec] : gSections) sec.cells.clear(), sec.wantHash = 0;
  uint64_t viewSeed = 0xcbf29ce484222325ULL ^ (static_cast<uint64_t>(view.rotation & 3) * 0x100000001b3ULL) ^
                      (view.mirror ? 0x9e3779b97f4a7c15ULL : 0ULL);
  viewSeed = (viewSeed ^ static_cast<uint64_t>(view.layers)) * 0x100000001b3ULL;
  viewSeed = (viewSeed ^ static_cast<uint64_t>(view.sliceBy)) * 0x100000001b3ULL;
  viewSeed = (viewSeed ^ static_cast<uint32_t>(view.layer)) * 0x100000001b3ULL;
  for (unsigned char c : view.layerMaterial) viewSeed = (viewSeed ^ c) * 0x100000001b3ULL;
  auto floorDiv = [](int v) { return v >= 0 ? v / kSection : -((-v + kSection - 1) / kSection); };
  auto add = [&](const BlockCell &b) {
    const std::array<int, 3> key{floorDiv(b.x), floorDiv(b.y), floorDiv(b.z)};
    Section &sec = gSections[key];
    sec.origin = {key[0] * kSection, key[1] * kSection, key[2] * kSection};
    sec.cells.push_back(b);
    uint64_t h = (sec.wantHash ? sec.wantHash : viewSeed) ^ 0xcbf29ce484222325ULL;
    // The face count stands for the neighbours: the world path culls against them.
    for (int v : {b.x, b.y, b.z, static_cast<int>(b.palette), static_cast<int>(b.quadCount)}) h = (h ^ static_cast<uint32_t>(v)) * 0x100000001b3ULL;
    if (b.packModel) {
      // With an unchanged structure and view, its original cell determines the skin and per-cell NBT.
      for (int v : mesh.origin)
        h = (h ^ static_cast<uint32_t>(v)) * 0x100000001b3ULL;
    }
    sec.wantHash = h;
  };
  for (const BlockCell &b : mesh.models)
    add(b);
  for (const BlockCell &b : mesh.blocks) add(b);
  if (gWorldTess)
    for (const BlockCell &b : mesh.parts) add(b);
  for (auto it = gSections.begin(); it != gSections.end();) {
    if (it->second.cells.empty()) {
      freeMesh(it->second);
      it = gSections.erase(it);
    } else {
      ++it;
    }
  }
}

// Points the world tessellator's neighbour grid at a section and fills it with the schematic's blocks, fully lit, so
// shapes, culling and connections follow the schematic. Cells it does not want are left to the game, which looks them up
// in the world. False (and off for good) when the grid is not where it should be.
bool prepareGrid(char *bt, const Section &sec, const HologramMesh &mesh, const Structure &s, const View &view) {
  constexpr int kGrid = 20, kCells = kGrid * kGrid * kGrid;
  const int32_t origin[3] = {sec.origin[0], sec.origin[1], sec.origin[2]};
  gPrepare(bt, origin);
  auto **blocks = reinterpret_cast<const void **>(bt + off::BlockTessellator_gridBlocks);
  auto **connect = reinterpret_cast<const void **>(bt + off::BlockTessellator_gridConnect);
  auto *light = reinterpret_cast<uint16_t *>(bt + off::BlockTessellator_gridLight);
  int32_t lo[3];
  std::memcpy(lo, bt + off::BlockTessellator_gridMin, sizeof(lo));
  const void *unset = blocks[0];
  const bool ok = lo[0] == origin[0] - 2 && lo[1] == origin[1] - 2 && lo[2] == origin[2] - 2 && unset &&
                  std::all_of(blocks, blocks + kCells, [&](const void *p) { return p == unset; }) &&
                  std::all_of(connect, connect + kCells, [&](const void *p) { return p == unset; }) &&
                  std::all_of(light, light + kCells, [](uint16_t v) { return v == 0xFFFF; }) &&
                  std::memcmp(bt + off::BlockTessellator_region, bt + off::BlockTessellator_gridRegion, sizeof(void *)) == 0;
  if (!ok) {
    gWorldTess = nullptr;
    gSectionsStructure = nullptr;  // regroup without the non-cube blocks
    androidInfo("BE-Matica: Textured world models off: unexpected neighbour grid layout");
    return false;
  }
  std::fill_n(light, kCells, uint16_t{0x000F});  // what the game itself uses outside the grid
  const SliceFilter filter = makeSliceFilter(s, view);
  for (int x = 0, i = 0; x < kGrid; ++x)
    for (int y = 0; y < kGrid; ++y)
      for (int z = 0; z < kGrid; ++z, ++i) {
        const int32_t p = expectedAt(s, mesh.origin, view, filter, {lo[0] + x, lo[1] + y, lo[2] + z});
        if (p < 0) continue;
        if (const void *block = gPalette.get(s, view, p)) blocks[i] = connect[i] = block;
      }
  return true;
}

// Draws one block at its world position through the world tessellator. True when the model is complete, even if every
// face was hidden by a neighbour. `grew`: it added vertices.
bool appendWorld(char *bt, void *tess, const void *block, const Section &sec, const BlockCell &b, bool water, bool &grew) {
  auto *offset = reinterpret_cast<float *>(static_cast<char *>(tess) + off::Tessellator_postTransformOffset);
  auto colors = [&](uint32_t *&begin) {
    uint32_t *end = nullptr;
    std::memcpy(&begin, static_cast<char *>(tess) + off::Tessellator_colors, 8);
    std::memcpy(&end, static_cast<char *>(tess) + off::Tessellator_colors + 8, 8);
    return begin && end > begin ? static_cast<size_t>(end - begin) : 0;
  };
  for (int k = 0; k < 3; ++k) offset[k] = static_cast<float>(-sec.origin[k]);
  const int32_t pos[3] = {b.x, b.y, b.z};
  const int32_t layer = gRenderLayer(block);
  std::memcpy(bt + off::BlockTessellator_renderLayer, &layer, sizeof(layer));
  uint32_t *c = nullptr;
  const size_t before = colors(c);
  gTessInWorld(bt, tess, block, pos, true);
  const size_t after = colors(c);
  setVertexAlpha(tess, before, after, water);  // the world packs tint data in alpha, our material reads opacity
  if (after > before) grew = true, gPalette.drawn[b.palette] = 1;
  return gPalette.drawn[b.palette] != 0;
}

void buildSection(Section &sec, void *tess, char *blockTess, char *worldTess, const HologramMesh &mesh, const Structure &s,
                  const View &view, Clock::time_point deadline) {
  if (sec.hash != sec.wantHash || sec.built) {
    if (sec.hash != sec.wantHash) sec.retries = 0;
    freeMesh(sec);
    sec.emitted.clear();
    sec.nextCell = 0;
    sec.retry = sec.built = false;
    sec.hash = sec.wantHash;
  }
  bool grew = false;
  gUsedFallback = false;
  const bool packModel = sec.cells[sec.nextCell].packModel;
  if (worldTess && !packModel) {
    if (gPalette.stale) gPalette.reset(s.palette.size());
    if (!prepareGrid(worldTess, sec, mesh, s, view)) return;
    gUsedFallback = gPalette.stale;
  }
  const auto data = packModel ? atlas() : nullptr;
  gBegin(tess, nullptr, QuadList, static_cast<int>((sec.cells.size() - sec.nextCell) * 24), 0);
  float *offset = reinterpret_cast<float *>(static_cast<char *>(tess) + off::Tessellator_postTransformOffset);
  // Preparing the grid can use up the budget on a slow phone: always get some blocks done.
  for (int done = 0; sec.nextCell < sec.cells.size() && sec.cells[sec.nextCell].packModel == packModel &&
                     (done < (packModel ? 1 : 64) || Clock::now() < deadline);
       ++done) {
    const uint32_t index = sec.nextCell++;
    const auto &b = sec.cells[index];
    if (b.palette < 0 || static_cast<size_t>(b.palette) >= s.palette.size()) continue;
    if (packModel) {
      if (!data) continue;
      offset[0] = offset[1] = offset[2] = 0;
      for (size_t i = b.quadStart; i < size_t(b.quadStart) + b.quadCount; ++i)
        modelPixels(*data, mesh.quads[i], mesh.uvs[i], [&](const uint8_t *rgba, const auto &vertices) {
          const float light = mesh.uvs[i].shade / 255.f;
          gColor(tess, rgba[0] * light, rgba[1] * light, rgba[2] * light, rgba[3] / 255.f * gGhostAlpha);
          for (auto v : vertices)
            gVertex(tess, v.x - sec.origin[0], v.y - sec.origin[1], v.z - sec.origin[2]);
          grew = true;
        });
      sec.emitted.push_back(index);
      continue;
    }
    if (worldTess) {
      const void *block = gPalette.get(s, view, b.palette);
      if (block && appendWorld(worldTess, tess, block, sec, b, isWater(s.palette[b.palette].name), grew)) sec.emitted.push_back(index);
      continue;
    }
    if (gEmptyModels.ids.contains(b.palette)) continue;
    const void *block = blockFor(s.palette[b.palette], view);
    if (!block) continue;
    offset[0] = offset[1] = offset[2] = 0.0f;
    char *pb = nullptr, *pe = nullptr;
    std::memcpy(&pb, static_cast<char *>(tess) + 0x10, 8);
    std::memcpy(&pe, static_cast<char *>(tess) + 0x18, 8);
    const size_t before = pb && pe > pb ? static_cast<size_t>(pe - pb) / 12 : 0;
    gAppend(blockTess, tess, block);
    std::memcpy(&pb, static_cast<char *>(tess) + 0x10, 8);
    std::memcpy(&pe, static_cast<char *>(tess) + 0x18, 8);
    const size_t after = pb && pe > pb ? static_cast<size_t>(pe - pb) / 12 : 0;
    if (!gEmptyModels.emitted(b.palette, before, after)) continue;
    sec.emitted.push_back(index);
    grew = true;
    setVertexAlpha(tess, before, after, isWater(s.palette[b.palette].name));
    float *pos = reinterpret_cast<float *>(pb);
    // appendTessellatedBlock centres the model with setOffset(-0.5); corner it again, then place it in the section.
    const float tx = b.x - sec.origin[0] + 0.5f, ty = b.y - sec.origin[1] + 0.5f, tz = b.z - sec.origin[2] + 0.5f;
    for (size_t i = before; i < after; ++i) pos[i * 3] += tx, pos[i * 3 + 1] += ty, pos[i * 3 + 2] += tz;
  }
  if (grew) {
    static constexpr char kName[] = "BE-Matica";
    sec.parts.push_back({new MeshBuf(gTessEnd(tess, 0, kName, static_cast<int>(sizeof(kName) - 1), 1)), packModel});
  }
  gTessClear(tess);
  if (worldTess && !packModel) { // leave no schematic blocks behind for the game's own draws
    const int32_t origin[3] = {sec.origin[0], sec.origin[1], sec.origin[2]};
    gPrepare(worldTess, origin);
  }
  sec.built = sec.nextCell == sec.cells.size();
  sec.retry |= gUsedFallback;  // stale: rebuilt once the states can be looked up
  if (sec.built && sec.retry) sec.retryAt = Clock::now() + std::chrono::seconds(1 << std::min(sec.retries++, 5));
}

// Top of the world matrix stack (column-major mat4), or null. Learned from LHolo by MarmieQi (GPL-3.0).
float *worldMatrix(void *screenContext) {
  const char *stack = nullptr, *map = nullptr, *block = nullptr;
  if (!readPtr(screenContext, ScreenContext_worldMatrixStack, stack)) return nullptr;
  uint64_t start = 0, size = 0;
  if (!readPtr(stack, 0x50, map) || !safeRead(stack + 0x68, &start, 8) || !safeRead(stack + 0x70, &size, 8)) return nullptr;
  if (size == 0 || size > 1024) return nullptr;
  const uint64_t top = start + size - 1;
  if (!readPtr(map, static_cast<unsigned>((top / 64) * 8), block)) return nullptr;
  float *m = reinterpret_cast<float *>(const_cast<char *>(block) + (top % 64) * 64);
  float probe[16];
  if (!safeRead(m, probe, sizeof(probe))) return nullptr;
  for (float f : probe)
    if (!std::isfinite(f)) return nullptr;
  return m;
}

// False when the cached path cannot run this frame (caller uses the near-camera path).
bool drawCached(void *screenContext, void *tess, const char *levelRenderer, char *blockTess, void *material, void *selectionMat,
                const void *slot0, void *extra, const HologramMesh &mesh, const Structure &s, const View &view, const Vec3f &cam,
                size_t &drawnSections, NativeCoverage &coverage) {
  drawnSections = 0;
  if (!gTessEnd || !gRenderMeshTex) return false;
  float *matrix = worldMatrix(screenContext);
  if (!matrix) return false;
  if (mesh.generation != gSectionsGeneration || &s != gSectionsStructure || !gHaveSectionsView || view != gSectionsView)
    regroup(mesh, s, view);
  if (gSections.empty()) return true;
  const auto now = Clock::now(), deadline = now + kBuildBudget;

  // Build the nearest stale sections first, a few per frame.
  char *worldTess = gWorldTess ? gWorldTess(levelRenderer) : nullptr;
  if (!gTessBusy(tess) && (worldTess || !gWorldTess)) {  // no player region yet: wait, the sections hold non-cubes
    std::vector<std::pair<float, Section *>> order;
    for (auto &[k, sec] : gSections) {
      const float dx = sec.origin[0] + 8 - cam.x, dy = sec.origin[1] + 8 - cam.y, dz = sec.origin[2] + 8 - cam.z;
      order.emplace_back(dx * dx + dy * dy + dz * dz, &sec);
    }
    std::sort(order.begin(), order.end(), [](auto &a, auto &b) { return a.first < b.first; });
    std::vector<Section *> stale;
    size_t blocks = 0;
    for (auto &[d2, sec] : order) {
      blocks += sec->cells.size();
      if (blocks > kMaxCachedBlocks) {
        // The margin keeps sections at the limit from being freed and rebuilt on every step.
        if (blocks > kMaxCachedBlocks + kMaxCachedBlocks / 4 && !sec->parts.empty()) {
          freeMesh(*sec);
          sec->emitted.clear();
          sec->nextCell = 0;
          sec->built = false;
        }
        continue;
      }
      if (sec->built && sec->hash == sec->wantHash && (!sec->retry || now < sec->retryAt)) continue;
      if (stale.size() < kBuildsPerFrame) stale.push_back(sec);
    }
    float *offset = reinterpret_cast<float *>(static_cast<char *>(tess) + off::Tessellator_postTransformOffset);
    float savedOffset[3];
    std::memcpy(savedOffset, offset, sizeof(savedOffset));
    int32_t savedLayer = 0;
    if (worldTess) std::memcpy(&savedLayer, worldTess + off::BlockTessellator_renderLayer, sizeof(savedLayer));
    for (size_t i = 0; i < stale.size() && Clock::now() < deadline && (gWorldTess || !worldTess); ++i)
      buildSection(*stale[i], tess, blockTess, worldTess, mesh, s, view, deadline);
    if (worldTess) std::memcpy(worldTess + off::BlockTessellator_renderLayer, &savedLayer, sizeof(savedLayer));
    std::memcpy(offset, savedOffset, sizeof(savedOffset));
  }

  float saved[16];
  std::memcpy(saved, matrix, sizeof(saved));
  for (auto &[k, sec] : gSections) {
    if (sec.emitted.empty() || sec.hash != sec.wantHash) continue;
    const float dx = sec.origin[0] - cam.x, dy = sec.origin[1] - cam.y, dz = sec.origin[2] - cam.z;
    const float cx = dx + 8, cy = dy + 8, cz = dz + 8;
    if (cx * cx + cy * cy + cz * cz > kCachedRadius * kCachedRadius) continue;
    for (int r = 0; r < 4; ++r) matrix[12 + r] = saved[12 + r] + dx * saved[r] + dy * saved[4 + r] + dz * saved[8 + r];
    for (auto part : sec.parts) {
      if (part.packModel && !selectionMat) continue;
      gMeshRender(part.mesh, static_cast<char *>(screenContext) + 0x10, part.packModel ? selectionMat : material, slot0, 0, 0, extra,
                  nullptr);
    }
    for (uint32_t index : sec.emitted)
      if (selectionMat || !sec.cells[index].packModel) coverage.mark(sec.cells[index]);
    ++drawnSections;
  }
  std::memcpy(matrix, saved, sizeof(saved));
  return true;
}

}  // namespace

void setCacheDir(const std::filesystem::path &dir) { gCacheDir = dir; }

std::shared_ptr<const TextureAtlas> atlas() {
  std::lock_guard lock(gAtlasMu);
  return gAtlasData;
}

bool atlasWanted() { return gEnabled && atlas() != nullptr; }

void snapshotViewProjections() { glquads::snapshotViewProjections(); }

bool captureViewProjection(float out[16]) { return glquads::captureViewProjection(out); }

bool drawAtlas(const HologramMesh &mesh, const std::array<int, 3> &origin, const Vec3f &cam, float alpha, const float viewProj[16]) {
  static const TextureAtlas *uploaded = nullptr;
  static bool uploadOk = false;
  const auto data = atlas();
  if (!data) return false;
  if (uploaded != data.get()) {  // GL objects belong to the render thread, which is the only caller
    uploaded = data.get();
    uploadOk = glquads::uploadAtlas(*data);
  }
  if (!uploadOk) return false;
  const auto t0 = std::chrono::steady_clock::now();
  const Vec3f base{static_cast<float>(origin[0]), static_cast<float>(origin[1]), static_cast<float>(origin[2])};
  const Vec3f offset{static_cast<float>(origin[0] - static_cast<double>(cam.x)), static_cast<float>(origin[1] - static_cast<double>(cam.y)),
                     static_cast<float>(origin[2] - static_cast<double>(cam.z))};
  const bool ok = glquads::draw(mesh, base, offset, viewProj, alpha);
  static unsigned frames = 0;
  static bool firstLogged = false;
  if (ok && (!firstLogged || (frames++ % 600) == 0)) {
    firstLogged = true;
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    androidInfo("BE-Matica: Atlas GL draw %zu faces in %lld us", mesh.quads.size(), static_cast<long long>(us));
  }
  return ok;
}

void install(pl::log::Logger &log, Vertex vertex, Color color) {
  gVertex = vertex, gColor = color;
  if (!kAllowed) return;
  struct Want {
    const char *name, *sig;
    void **out;
    const char *tail = nullptr;
    uintptr_t tailOffset = 16;
    bool optional = false;
  };
  // Verified unique tails on MC 1.26.70.3 for functions whose game.hpp signature minus 16 bytes is not unique.
  constexpr const char *kTessBeginTail =
      "FD 03 00 91 08 60 4A 39 09 54 49 39 08 01 09 2A 28 0E 00 35 F3 03 00 AA";
  constexpr const char *kAppendBlockTail =
      "FA 67 1A A9 F8 5F 1B A9 F6 57 1C A9 F4 4F 1D A9 FD 03 06 91 5C D0 3B D5 F3 03 00 AA";
  constexpr const char *kBlockLookupTail =
      "FF 03 07 D1 FD 7B 17 A9 FC C3 00 F9 F8 5F 19 A9 F6 57 1A A9 F4 4F 1B A9 FD C3 05 91 58 D0 3B D5 F3 03 00 AA E0 43 00 91";
  constexpr const char *kMeshDtorTail =
      "60 26 41 F9 60 00 00 B4 60 2A 01 F9 ? ? ? ? 74 E6 40 F9";
  void *sigTessEnd = nullptr, *sigMeshDtor = nullptr;
  WorldBlockTessellatorFn worldTess = nullptr;
  const Want wants[] = {
      {"TessellatorBegin", sig::TessellatorBegin, reinterpret_cast<void **>(&gBegin), kTessBeginTail, 16},
      {"RenderMeshImmediately", sig::RenderMeshImmediately, reinterpret_cast<void **>(&gRenderMesh)},
      {"AppendTessellatedBlock", sig::AppendTessellatedBlock, reinterpret_cast<void **>(&gAppend), kAppendBlockTail, 16},
      {"TextureVariantWrap", sig::TextureVariantWrap, reinterpret_cast<void **>(&gWrap)},
      {"BlockRegistry", sig::BlockRegistry, reinterpret_cast<void **>(&gRegistry), "", 0},
      {"BlockLookupByName", sig::BlockLookupByName, reinterpret_cast<void **>(&gLookup), kBlockLookupTail, 16},
      {"TessellatorEnd", sig::TessellatorEnd, &sigTessEnd, nullptr, 16, true},
      {"MeshDtor", sig::MeshDtor, &sigMeshDtor, kMeshDtorTail, 20, true},
      {"WorldBlockTessellator", sig::WorldBlockTessellator, reinterpret_cast<void **>(&worldTess), nullptr, 16, true},
      {"BlockTessellatorPrepare", sig::BlockTessellatorPrepare, reinterpret_cast<void **>(&gPrepare), nullptr, 16, true},
      {"TessellateInWorld", sig::TessellateInWorld, reinterpret_cast<void **>(&gTessInWorld), nullptr, 16, true},
      {"BlockRenderLayer", sig::BlockRenderLayer, reinterpret_cast<void **>(&gRenderLayer), nullptr, 16, true},
  };
  std::vector<SigTarget> targets;
  targets.reserve(std::size(wants));
  for (const auto &w : wants) targets.push_back({w.name, w.sig, w.tail, w.tailOffset});
  std::vector<std::string> fellBack;
  // Per-signature resolution avoids receiving a preloader-owned STL container across the DSO boundary.
  auto found = resolveWithPrologueFallback(
      targets, [](std::string_view sig) { return pl::memory::resolveSignature(sig, "libminecraftpe.so"); }, &fellBack);
  for (const std::string &name : fellBack)
    logMessage(log, 'I', "BE-Matica: Textured {} was already hooked by another mod, resolved via prologue-free tail", name);
  if (!found[sig::BlockRegistry] && found[sig::BlockLookupByName] > 12) {
    uint32_t insns[3]{};
    const uintptr_t cand = found[sig::BlockLookupByName] - 12;
    if (safeRead(reinterpret_cast<const void *>(cand), insns, sizeof(insns)) && looksLikeAdrpAddRet(insns))
      found[sig::BlockRegistry] = cand;
  }
  for (const auto &w : wants) {
    const auto it = found.find(w.sig);
    if (it == found.end() || !it->second) {
      if (w.optional) continue;
      logMessage(log, 'I', "BE-Matica: Textured unavailable (signature not found: {})", w.name);
      return;
    }
    *w.out = reinterpret_cast<void *>(it->second);
  }
  // Slot-0 renderMeshImmediately sits 0x4e4 after the plain overload in 1.26.70.3; accept either exact prologue or
  // its +0x10 tail (in case another mod hooked its first 16 bytes).
  {
    static constexpr uint32_t kProlog[] = {0xa9bb7bfd, 0xf9000bfc, 0xa9025ff8, 0xa90357f6, 0xa9044ff4, 0x910003fd};
    static constexpr uint32_t kTail[] = {0xa9044ff4, 0x910003fd, 0xd109c3ff, 0xd53bd058};  // +0x10..+0x20
    const char *cand = reinterpret_cast<const char *>(gRenderMesh) + 0x4e4;
    uint32_t got[8]{};
    if (safeRead(cand, got, sizeof(got)) &&
        (std::memcmp(got, kProlog, sizeof(kProlog)) == 0 || std::memcmp(got + 4, kTail, sizeof(kTail)) == 0))
      gRenderMeshTex = reinterpret_cast<RenderMeshTexFn>(const_cast<char *>(cand));
    logMessage(log, 'I', "BE-Matica: Textured slot-0 renderMeshImmediately {}", gRenderMeshTex ? "found" : "NOT found (blocks draw untextured)");
  }
  if (gRenderMeshTex && sigTessEnd && sigMeshDtor) {
    // Decode the 5 helper BL targets structurally (no hardcoded offsets), anchored to TessellatorEnd and MeshDtor.
    uint32_t code[64]{};
    RenderMeshTexHelpers h{};
    const auto fnAddr = untag(reinterpret_cast<const void *>(gRenderMeshTex));
    if (safeRead(reinterpret_cast<const void *>(fnAddr), code, sizeof(code)) &&
        decodeRenderMeshTexBls(fnAddr, code, std::size(code), untag(sigTessEnd), untag(sigMeshDtor), h)) {
      gTessBusy = reinterpret_cast<TessBusyFn>(h.tessBusy);
      gTessEnd = reinterpret_cast<TessEndFn>(h.tessEnd);
      gMeshRender = reinterpret_cast<MeshRenderFn>(h.meshRender);
      gMeshDtor = reinterpret_cast<MeshDtorFn>(h.meshDtor);
      gTessClear = reinterpret_cast<TessClearFn>(h.tessClear);
    }
    const bool all = gTessBusy && gTessEnd && gMeshRender && gMeshDtor && gTessClear;
    if (!all) gTessBusy = nullptr, gTessEnd = nullptr, gMeshRender = nullptr, gMeshDtor = nullptr, gTessClear = nullptr;
    logMessage(log, 'I', "BE-Matica: Textured cached meshes {}", all ? "available" : "unavailable (drawing near the camera only)");
  }
  // Only the cached path uses it. Set last and from here only: the render thread starts after gReady.
  gWorldTess = gTessEnd && worldTess && gPrepare && gTessInWorld && gRenderLayer ? worldTess : nullptr;
  logMessage(log, 'I', "BE-Matica: Textured world models {}", gWorldTess ? "available" : "unavailable (inventory models, shapes for the rest)");
  gReady = true;
  logMessage(log, 'I', "BE-Matica: Textured ready (all signatures resolved)");
}

void uninstall() { gReady = false; }

void setEnabled(bool on) {
  gEnabled = on && kAllowed;
  androidInfo("BE-Matica: Textured %s", gEnabled ? "enabled" : "disabled");
  if (gEnabled && !gCacheDir.empty() && !gPrepareStarted.exchange(true)) std::thread(prepareAtlas, gCacheDir).detach();
}
bool enabled() { return gEnabled && gReady; }

bool draw(void *screenContext, void *tess, const char *levelRenderer, const char *lrp, const HologramMesh &mesh,
          const Structure &s, const View &view, const Vec3f &cam, NativeCoverage &coverage,
          float alpha) {
  coverage.reset(mesh.quads.size());
  gEmptyModels.begin(mesh.generation);

  if (!enabled()) return false;
  static bool failedLogged = false;
  auto fail = [&](const char *why) {
    if (!failedLogged) androidInfo("BE-Matica: Textured falling back to boxes (%s)", why);
    failedLogged = true;
    return false;
  };

  char *clientInstance = nullptr, *blockTess = nullptr, *itemInHand = nullptr;
  if (!readPtr(levelRenderer, off::LevelRenderer_clientInstance, clientInstance)) return fail("no ClientInstance");
  if (!readPtr(clientInstance, off::ClientInstance_blockTessellator, blockTess)) return fail("no BlockTessellator");
  if (!readPtr(clientInstance, off::ClientInstance_itemInHandRenderer, itemInHand)) return fail("no ItemInHandRenderer");
  // entity_alphablend: textured on 1.26.60 (device 2026-11-06) and honours the ghost alpha set in the shader colour.
  void *material = itemInHand + off::ItemInHandRenderer_matBlendBlock;
  void *materialPtr = nullptr;
  if (!safeRead(material, &materialPtr, 8) || !materialPtr) return fail("held-block material not set");
  char *texture = atlasTexture(levelRenderer);
  if (!texture) return fail("atlas not available");
  // Slot-0 texture: variant index 1 = the atlas object's two shared_ptrs (0x20 bytes) as they are. The game copies
  // them (taking references) into its own list and releases that copy; this stack alias is never destroyed.
  alignas(16) unsigned char slot0[0x28]{};
  alignas(16) unsigned char extra[0x58]{};  // no second texture, like the game's own outline draws
  if (!safeRead(levelRenderer + off::LevelRenderer_atlasTexture, slot0, 0x20)) return fail("atlas not readable");
  const uint32_t variantIndex = 1;
  std::memcpy(slot0 + 0x20, &variantIndex, 4);
  auto render = [&] {
    if (gRenderMeshTex) gRenderMeshTex(screenContext, tess, material, slot0, extra);
    else gRenderMesh(screenContext, tess, material, texture);
  };
  static bool stagesLogged = false;
  if (!stagesLogged) {
    stagesLogged = true;
    androidInfo("BE-Matica: Textured material entity_alphablend %p (ItemInHandRenderer+%#x), BlockTessellator %p", materialPtr,
         off::ItemInHandRenderer_matBlendBlock, static_cast<void *>(blockTess));
  }
  failedLogged = false;

  const auto t0 = std::chrono::steady_clock::now();
  size_t sections = 0;
  if (alpha != gGhostAlpha) {  // cached meshes carry the old alpha
    gGhostAlpha = alpha;
    for (auto &[k, sec] : gSections) {
      freeMesh(sec);
      sec.emitted.clear();
      sec.nextCell = 0;
      sec.built = false;
    }
  }
  auto *selectionMat = const_cast<char *>(lrp) + off::LevelRendererPlayer_selectionOverlayMat;
  void *selection = nullptr;
  if (!safeRead(selectionMat, &selection, sizeof(selection)) || !selection) selectionMat = nullptr;
  const bool cached = drawCached(screenContext, tess, levelRenderer, blockTess, material, selectionMat, slot0, extra, mesh, s, view,
                                 cam, sections, coverage);
  static int lastCached = -1;
  if (static_cast<int>(cached) != lastCached) {
    lastCached = cached;
    androidInfo("BE-Matica: Textured path: %s", cached ? "cached section meshes" : "near-camera blocks every frame");
  }
  if (cached) {
    static unsigned frames = 0;
    if ((frames++ % 600) == 0) {
      const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
      androidInfo("BE-Matica: Textured cached draw %zu of %zu sections within %.0f blocks in %lld us", sections, gSections.size(),
           kCachedRadius, static_cast<long long>(us));
    }
    return true;
  }
  float *offset = reinterpret_cast<float *>(static_cast<char *>(tess) + off::Tessellator_postTransformOffset);
  float saved[3];
  std::memcpy(saved, offset, sizeof(saved));
  // 1.26.60's appendTessellatedBlock sets the offset to -0.5 itself (0xaaada80 -> setOffset 0xac2c690), so blocks are
  // placed with the tessellator's vertex matrix instead, which Tessellator::vertex applies before the offset.
  char *matFlag = static_cast<char *>(tess) + off::Tessellator_useTransform;
  float *matrix = reinterpret_cast<float *>(static_cast<char *>(tess) + off::Tessellator_transform);
  char savedFlag = *matFlag;
  float savedMatrix[16];
  std::memcpy(savedMatrix, matrix, sizeof(savedMatrix));
  static constexpr float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  (void)kIdentity;
  // Positions live in a std::vector<Vec3> at Tessellator+0x10 (Tessellator::vertex 0xac2ad74); whatever path the
  // block's model takes, its new positions are moved into place there after appending.
  auto positions = [&](float *&begin, size_t &count) {
    char *b = nullptr, *e = nullptr;
    std::memcpy(&b, static_cast<char *>(tess) + 0x10, 8);
    std::memcpy(&e, static_cast<char *>(tess) + 0x18, 8);
    begin = reinterpret_cast<float *>(b);
    count = b && e > b ? static_cast<size_t>(e - b) / 12 : 0;
  };
  size_t inBatch = 0, drawn = 0, attempted = 0;
  uint64_t vertices = 0;
  for (const auto &b : mesh.blocks) {
    if (attempted >= kMaxBlocksPerFrame) break;
    const float dx = b.x + 0.5f - cam.x, dy = b.y + 0.5f - cam.y, dz = b.z + 0.5f - cam.z;
    if (dx * dx + dy * dy + dz * dz > kRadius * kRadius) continue;
    if (b.palette < 0 || static_cast<size_t>(b.palette) >= s.palette.size()) continue;
    if (gEmptyModels.ids.contains(b.palette)) continue;
    const void *block = blockFor(s.palette[b.palette], view);
    if (!block) continue;
    if (inBatch == 0) gBegin(tess, nullptr, QuadList, static_cast<int>(kBatch * 24), 0);
    offset[0] = offset[1] = offset[2] = 0.0f;
    float *pos = nullptr;
    size_t before = 0, after = 0;
    positions(pos, before);
    gAppend(blockTess, tess, block);
    positions(pos, after);
    const bool emitted = gEmptyModels.emitted(b.palette, before, after);
    setVertexAlpha(tess, before, after, isWater(s.palette[b.palette].name));
    // The model is centred by the game's own setOffset(-0.5) on most paths; corner it again, then place it.
    const float tx = b.x - cam.x + 0.5f, ty = b.y - cam.y + 0.5f, tz = b.z - cam.z + 0.5f;
    for (size_t i = before; i < after; ++i) pos[i * 3] += tx, pos[i * 3 + 1] += ty, pos[i * 3 + 2] += tz;
    if (emitted) {
      coverage.mark(b);
      vertices += after - before;
    }
    ++attempted;
    if (emitted) ++drawn;
    if (++inBatch == kBatch) {
      render();
      inBatch = 0;
    }
  }
  if (inBatch) render();
  std::memcpy(offset, saved, sizeof(saved));
  std::memcpy(matrix, savedMatrix, sizeof(savedMatrix));
  *matFlag = savedFlag;

  static unsigned frames = 0;
  if (drawn > 0 && (frames++ % 600) == 0) {
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    androidInfo("BE-Matica: Textured draw %zu blocks (~%llu vertices) within %.0f blocks in %lld us", drawn,
         static_cast<unsigned long long>(vertices), kRadius, static_cast<long long>(us));
  }
  return true;
}

}  // namespace bematica::textured
