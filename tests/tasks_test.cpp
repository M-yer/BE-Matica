// Build tasks: save / load / replace / delete round trips.
#include "tasks.hpp"

#include <cassert>

namespace fs = std::filesystem;
using namespace bematica::tasks;

int main() {
  const fs::path file = fs::temp_directory_path() / "bematica_tasks_test.txt";
  fs::remove(file);
  assert(load(file).empty());  // missing file

  std::vector<Task> tasks;
  Task a{.name = "Castle", .file = "castle.mcstructure", .origin = {-120, 64, 305}, .built = 12, .total = 900};
  a.view = {.rotation = 3, .mirror = true, .layers = bematica::View::Layers::UpTo, .layer = 7};
  assert(put(tasks, a));
  assert(put(tasks, {.name = "Farm", .file = "sub/farm.litematic"}));
  assert(!put(tasks, {.name = "  ", .file = "x"}) && !put(tasks, {.name = "x", .file = ""}));
  save(file, tasks);
  assert(load(file) == tasks);  // round trip keeps every field

  a.built = 400, a.name = "castle";  // same name, other case: replaces
  assert(put(tasks, a) && tasks.size() == 2 && tasks[0].built == 400 && tasks[0].name == "castle");

  assert(put(tasks, {.name = "Tab\tName\n", .file = "f"}));  // control characters cannot break the file format
  save(file, tasks);
  const auto back = load(file);
  assert(back.size() == 3 && back[2].name == "Tab Name");

  assert(!remove(tasks, "nope") && remove(tasks, "Farm") && tasks.size() == 2);
  save(file, tasks);
  assert(load(file).size() == 2 && load(file)[0].name == "castle");

  assert(parse("bad line\nx\ty\t1,2\t0\t0\t0\t0\t0\t0\n").empty());  // damaged lines skipped
  assert(parse("a\tb\t1,2,3\t9\t0\t9\t-4\t1\t2\n")[0].view.rotation == 3);  // out-of-range values are clamped
  fs::remove(file);
  std::puts("tasks_test ok");
}
