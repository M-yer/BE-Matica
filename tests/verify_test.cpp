// Host-side test: cell classification, the incremental scanner and the marker geometry.
#include "verify.hpp"

#include <cstdio>
#include <vector>

using namespace bematica::verify;

namespace {
int failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                 \
    }                                                             \
  } while (0)
}  // namespace

int main() {
  CHECK(classify(true, true, false, false) == Cell::Missing);
  CHECK(classify(true, false, true, true) == Cell::Correct);
  CHECK(classify(true, false, true, false) == Cell::WrongState);
  CHECK(classify(true, false, false, true) == Cell::WrongType);
  CHECK(classify(false, true, false, false) == Cell::Skip);
  CHECK(classify(false, false, false, false) == Cell::Extra);

  // A world of 10 cells: the scan sees it in bounded batches, wraps, and tracks counts and changes.
  std::vector<Cell> world{Cell::Correct, Cell::Correct, Cell::Missing, Cell::WrongType, Cell::WrongState,
                          Cell::Extra,   Cell::Skip,    Cell::Missing, Cell::Correct,   Cell::Correct};
  Scanner s;
  s.reset(world.size());
  size_t visits = 0, changes = 0;
  auto visit = [&](size_t i) { return ++visits, world[i]; };
  auto change = [&](size_t, Cell, Cell) { ++changes; };
  s.step(4, visit, change);
  CHECK(visits == 4 && changes == 4 && s.sweeps() == 0);  // Skip -> Correct/Missing/WrongType counted as changes
  CHECK(s.counts().correct == 2 && s.counts().missing == 1 && s.counts().wrongType == 1);
  s.step(6, visit, change);
  CHECK(s.sweeps() == 1 && visits == 10);
  const Counts &c = s.counts();
  CHECK(c.correct == 4 && c.missing == 2 && c.wrongType == 1 && c.wrongState == 1 && c.extra == 1 && c.wanted() == 8);
  s.step(10, visit, change);  // nothing moved: no change reports
  CHECK(changes == 9 && s.sweeps() == 2);
  world[2] = Cell::Correct;  // the player builds one
  world[0] = Cell::Missing;  // and breaks another
  s.step(10, visit, change);
  CHECK(changes == 11 && s.counts().correct == 4 && s.counts().missing == 2);
  s.step(1000, visit, change);  // a budget past the size is one pass at most
  CHECK(visits == 40);
  CHECK(s.set(0, Cell::Correct) && !s.set(0, Cell::Correct) && s.counts().correct == 5);

  s.reset(3);
  CHECK(s.size() == 3 && s.counts().wanted() == 0 && s.sweeps() == 0 && s.state(1) == Cell::Skip);
  s.reset(0);
  s.step(5, [&](size_t) { return Cell::Correct; }, change);  // an empty structure never visits anything
  CHECK(s.sweeps() == 0);

  const std::vector<Marked> marked{{1, 2, 3, Cell::WrongType}, {4, 5, 6, Cell::Extra}, {7, 8, 9, Cell::Correct},
                                   {0, 0, 0, Cell::WrongState}};
  const Markers m = buildMarkers(marked, 100);
  CHECK(m.quads.size() == 3 * 12 && m.lines[0].size() == 12 && m.lines[1].size() == 12 && m.lines[2].size() == 12);
  CHECK(m.quads[0].r == 1.0f && m.quads[0].g < 0.5f);  // red first
  CHECK(buildMarkers(marked, 1).quads.size() == 12);
  CHECK(buildMarkers({}, 5).quads.empty());

  if (failures) return 1;
  std::printf("verify_test: ok\n");
  return 0;
}
