#pragma once

#include "mcstructure.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bematica {

// A selection: two cells, both included in the box.
struct Box {
  std::array<int, 3> min{}, max{};
  std::array<int, 3> size() const { return {max[0] - min[0] + 1, max[1] - min[1] + 1, max[2] - min[2] + 1}; }
  size_t volume() const {
    const auto s = size();
    return static_cast<size_t>(s[0]) * s[1] * s[2];
  }
};

Box boxOf(const std::array<int, 3> &a, const std::array<int, 3> &b);

// A structure block saves at most 64 x 384 x 64 cells (1.57 M). The cap is a little above that: two block-index layers
// of 4 bytes each make a 2 M cell file about 16 MB, half of what loadStructureFile accepts (32 MB), and the phone
// holds the palette indices (another 16 MB) while it captures.
constexpr size_t kMaxCaptureVolume = 2'000'000;
constexpr int kMaxCaptureSide = 512;

// Empty when the box can be captured, else the reason it can't.
std::string checkBox(const Box &box);

// Reads a box cell by cell in small steps, so the game thread never stalls. The world is read through `read`, which
// gives the cell's block as an opaque id (the game's Block address) and whether its chunk is loaded: an unloaded
// chunk reads as air, so without that flag a half-loaded area would be saved with holes in it.
class Capture {
public:
  struct Cell {
    bool loaded = true;
    uintptr_t block = 0;
  };
  using Reader = std::function<Cell(int x, int y, int z)>;

  explicit Capture(const Box &box);
  // Reads up to `budget` more cells; true once every cell has been read.
  bool step(const Reader &read, size_t budget);
  size_t done() const { return next_; }
  size_t total() const { return indices_.size(); }
  // Chunks (x, z in chunk units) with an unloaded part of the box, filled while stepping.
  const std::set<std::pair<int, int>> &missingChunks() const { return missing_; }
  // After step() returned true with no missing chunk: the structure, its palette made by `describe` once per distinct block.
  Structure build(const std::function<BlockState(uintptr_t)> &describe) const;

private:
  Box box_;
  size_t next_ = 0;
  std::vector<int32_t> indices_;  // palette index per cell, in Structure::index order
  std::vector<uintptr_t> ids_;
  std::unordered_map<uintptr_t, int32_t> idIndex_;
  std::set<std::pair<int, int>> missing_;
};

}  // namespace bematica
