// findStructures: subfolders, depth cap, hidden folders, first folder wins on a name clash.
#include "library.hpp"

#include <cassert>
#include <cstdio>
#include <fstream>

namespace fs = std::filesystem;

int main() {
  const fs::path root = fs::temp_directory_path() / "bematica_library_test";
  fs::remove_all(root);
  auto touch = [&](const fs::path &p) { fs::create_directories(p.parent_path()); std::ofstream(p) << "x"; };
  const fs::path own = root / "own", dl = root / "Download";
  touch(own / "a.mcstructure");
  touch(dl / "a.mcstructure");                   // hidden by own/a
  touch(dl / "b.litematic");
  touch(dl / "site" / "pack" / "c.mcstructure");  // depth 2
  touch(dl / "1" / "2" / "3" / "4" / "deep.litematic");  // 4 subfolder levels: beyond the cap
  touch(dl / ".thumbnails" / "h.mcstructure");
  touch(dl / "notes.txt");
  std::vector<fs::path> unreadable;
  const auto files = bematica::findStructures({own, dl, root / "missing"}, &unreadable);
  std::vector<std::string> names;
  for (const auto &f : files) names.push_back(f.filename().string());
  assert((names == std::vector<std::string>{"a.mcstructure", "b.litematic", "c.mcstructure"}));
  assert(files[0].parent_path() == own);
  assert(unreadable.size() == 1 && unreadable[0] == root / "missing");
  fs::remove_all(root);
  std::puts("Library tests passed");
}
