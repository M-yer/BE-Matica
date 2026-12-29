#pragma once

#include "litematic.hpp"
#include "mcstructure.hpp"
#include "mesh.hpp"

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bematica {

constexpr std::uintmax_t kMaxStructureFileSize = 500u << 20;

// Free memory reported by /proc/meminfo in bytes, or 0 when unavailable.
std::uintmax_t availableMemory();

// All .mcstructure and .litematic files in the given folders and their subfolders (3 levels, hidden ones skipped), sorted by file name. A name found in an
// earlier folder hides the same name in later ones. `unreadable` gets the folders that could not be listed.
std::vector<std::filesystem::path> findStructures(const std::vector<std::filesystem::path> &dirs,
                                                  std::vector<std::filesystem::path> *unreadable = nullptr);

// File management, only for structure files (.mcstructure/.litematic) that really sit inside one of `roots`: no ".." or
// symlinks in the way, and the file itself is no symlink. All three return false with a reason in `error`.
// `canonical` gets the resolved path of the file.
bool checkStructurePath(const std::filesystem::path &file, const std::vector<std::filesystem::path> &roots,
                        std::filesystem::path &canonical, std::string &error);
// `newName` is a bare file name; a missing extension gets the old one. Never overwrites. `renamed` gets the new path.
bool renameStructure(const std::filesystem::path &file, const std::string &newName,
                     const std::vector<std::filesystem::path> &roots, std::filesystem::path &renamed, std::string &error);
bool deleteStructure(const std::filesystem::path &file, const std::vector<std::filesystem::path> &roots,
                     std::string &error);

// Reads a .mcstructure, or converts a .litematic in memory. `maxMemoryBytes` overrides the /proc/meminfo budget (0 = auto).
bool loadStructureFile(const std::filesystem::path &file, Structure &out, std::string &error,
                       size_t maxMemoryBytes = 0);

// Reads and converts a .litematic file with the same size and free-memory guards as loadStructureFile.
bool loadLitematicFile(const std::filesystem::path &file, Structure &out, LitematicInfo &info, std::string &error,
                       size_t maxMemoryBytes = 0);

struct Material {
  std::string name;  // without the "minecraft:" prefix
  size_t count = 0;  // needed
  std::string was;  // the structure's own blocks this one replaces (substitution), comma separated
  size_t missing = 0;     // needed and not built correctly in the world yet (materialProgress only)
  size_t have = 0;        // in the player's inventory (materialProgress only)
  bool haveKnown = false; // false when the inventory could not be read
  bool operator==(const Material &) const = default;
};

// Blocks needed to build the structure, most-used first. Air and structure voids are left out.
std::vector<Material> countMaterials(const Structure &s);

// countMaterials plus how much of each is still missing and how much the player carries. `placed` holds the world cells
// (packWorld) the hologram found built; `visibleOnly` limits everything to the layers `view` shows. `inventory` maps item
// names ("minecraft:oak_planks") to the count in the player's inventory, null when unknown. Blocks of the second layer
// (waterlogging) are never tracked as built, so they stay missing.
std::vector<Material> materialProgress(const Structure &s, const std::array<int, 3> &origin, const View &view,
                                       bool visibleOnly, const std::unordered_set<uint64_t> &placed,
                                       const std::map<std::string, size_t> *inventory);

// Every block named `from` (without "minecraft:") becomes `to`. States that `to` also has keep the old block's value,
// so stairs stay turned the same way; the others come from `to`.
void substituteBlock(Structure &s, const std::string &from, const BlockState &to);

// Applies `subs` (from -> to, without "minecraft:") in order. Shares `original` without copying when `subs` is empty.
std::shared_ptr<const Structure> applySubstitutions(const std::shared_ptr<const Structure> &original,
                                                    const std::vector<std::pair<std::string, std::string>> &subs);

// Powered repeaters, comparators, unlit torches and lit lamps become the form their item places (see itemmap::placedForm),
// so they count, match the held item and get oriented like the rest. The comparator's lit bit is cleared with it.
void unpowerBlocks(Structure &s);

// The game only keeps this block on top of another one (dust, rails, floor buttons...), so that one has to come first.
bool needsFloor(const BlockState &b);

// Thread-safe rolling on-device log file (e.g. bematica.log next to settings.txt). Rotates to <path>.1 at maxBytes.
class FileLog {
public:
  void open(const std::filesystem::path &path, std::string details, size_t maxBytes = 2u << 20);
  void write(char level, std::string_view message);
  void close();
  std::string save(const std::filesystem::path &downloads, std::time_t now = std::time(nullptr));

private:
  void rotateLocked();
  std::mutex mu_;
  std::filesystem::path path_;
  std::string details_;
  size_t maxBytes_ = 0;
  size_t written_ = 0;
  std::ofstream out_;
};

FileLog &sessionLog();

}  // namespace bematica
