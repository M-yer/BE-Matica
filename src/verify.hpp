#pragma once

#include "mcstructure.hpp"
#include "mesh.hpp"

#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

// Build verifier, game-free: how one cell of the world compares with the structure, running totals, the
// incremental scan that keeps the reads per frame bounded, and the error marker geometry.
namespace bematica::verify {

enum class Cell : uint8_t {
  Skip,        // nothing to verify: structure leaves it alone, it is on a hidden layer, or it wants air and has air
  Missing,     // structure wants a block, world has air / something replaceable (the ghost block)
  Correct,
  WrongType,   // a different block
  WrongState,  // the right block with other states (stairs facing the wrong way)
  Extra,       // structure wants air, world has a block
  NeedsWater,  // the right block, but the water sharing its cell is not there yet (counts as missing)
};

struct Counts {
  size_t missing = 0, correct = 0, wrongType = 0, wrongState = 0, extra = 0;
  bool operator==(const Counts &) const = default;
  size_t wanted() const { return missing + correct + wrongType + wrongState; }  // cells the structure wants a block in
};

// `worldClear`: air or something a placement replaces. `sameState` only matters when `sameType`.
Cell classify(bool wantsBlock, bool worldClear, bool sameType, bool sameState);

// True for dynamic / runtime / auto-connected Bedrock state keys (door open_bit, redstone_signal, powered_bit,
// leaf persistent_bit/update_bit, crop age/growth, wall connections...) that should not trigger WrongState markers.
bool isDynamicStateKey(std::string_view key);
// True when `expected.states` contains at least one non-dynamic state worth checking against the world.
bool hasStaticStates(const BlockState &expected);
// Compares `expected.states` (transformed by `view` via orient::transformState) against `actualStates` read from the
// world block. Ignores dynamic state keys and any key missing from `actualStates` (never false-positives on fallback).
bool statesMatch(const BlockState &expected, const View &view, const nbt::Tag &actualStates);

// Walks cells 0..n-1 forever, a bounded batch per call, and keeps each cell's last result and the totals.
class Scanner {
public:
  void reset(size_t cells);
  size_t size() const { return states_.size(); }
  Cell state(size_t i) const { return states_[i]; }
  const Counts &counts() const { return counts_; }
  size_t sweeps() const { return sweeps_; }  // completed passes over every cell
  bool set(size_t i, Cell c);                // a known result (a block just placed); true if it changed

  // Checks the next `budget` cells (fewer only when the structure is smaller): visit(i) -> Cell, and
  // onChange(i, from, to) for each cell whose result differs from last time.
  template <class Visit, class Change> void step(size_t budget, Visit &&visit, Change &&onChange) {
    for (size_t n = std::min(budget, states_.size()); n > 0; --n) {
      const size_t i = cursor_;
      if (++cursor_ == states_.size()) cursor_ = 0, ++sweeps_;
      const Cell now = visit(i), was = states_[i];
      if (now != was) set(i, now), onChange(i, was, now);
    }
  }

private:
  void count(Cell c, int delta);
  std::vector<Cell> states_;
  Counts counts_;
  size_t cursor_ = 0, sweeps_ = 0;
};

struct Marked {
  int x, y, z;  // world block position
  Cell kind;    // WrongType, WrongState or Extra
};

// Fill faces (both windings, so face culling doesn't matter) and outline edges, one outline list per kind.
struct Markers {
  std::vector<Quad> quads;
  std::vector<Line> lines[3];  // WrongType, WrongState, Extra
};
Markers buildMarkers(const std::vector<Marked> &cells, size_t maxCells);
// Marker colour of WrongType / WrongState / Extra.
std::array<float, 3> markerColor(Cell kind);
inline size_t markerSlot(Cell kind) { return kind == Cell::WrongType ? 0 : kind == Cell::WrongState ? 1 : 2; }

}  // namespace bematica::verify
