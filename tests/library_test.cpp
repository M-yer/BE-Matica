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

  // Memory guards: decoded volume and file size must fail cleanly when exceeding budget.
  bematica::Structure big;
  big.size = {16, 16, 16};  // 4096 cells -> 32 KiB for 2 layers
  big.palette.push_back({"minecraft:stone", bematica::nbt::makeCompound(), 18168865});
  big.layers[0].assign(big.volume(), 0);
  big.layers[1].assign(big.volume(), -1);
  const auto bigBytes = bematica::saveMcstructure(big);
  const fs::path bigFile = root / "big.mcstructure";
  {
    std::ofstream out(bigFile, std::ios::binary);
    out.write(reinterpret_cast<const char *>(bigBytes.data()), static_cast<std::streamsize>(bigBytes.size()));
  }
  bematica::Structure loaded;
  std::string err;
  assert(!bematica::loadMcstructure(bigBytes, loaded, err, 1024));
  assert(err.find("memory") != std::string::npos);
  assert(!bematica::loadStructureFile(bigFile, loaded, err, 1024));
  assert(err.find("memory") != std::string::npos);
  assert(bematica::loadStructureFile(bigFile, loaded, err, 1u << 20));
  assert(loaded.volume() == big.volume());

  // Structure sharing: no-op substitutions share the original shared_ptr without copying.
  auto origPtr = std::make_shared<const bematica::Structure>(big);
  auto samePtr = bematica::applySubstitutions(origPtr, {});
  assert(samePtr.get() == origPtr.get());
  assert(origPtr.use_count() == 2);
  auto subPtr = bematica::applySubstitutions(origPtr, {{"stone", "cobblestone"}});
  assert(subPtr.get() != origPtr.get());
  assert(origPtr->palette[0].name == "minecraft:stone");
  assert(subPtr->palette[0].name == "minecraft:cobblestone");

  // Rolling on-device log file: writes timestamped lines and rotates at maxBytes (BUG-09).
  {
    const fs::path logPath = root / "bematica.log";
    bematica::FileLog log;
    log.open(logPath, 200);
    for (int i = 0; i < 12; ++i) log.write('I', "startup line " + std::to_string(i) + " payload");
    log.close();
    assert(fs::exists(logPath));
    assert(fs::exists(root / "bematica.log.1"));
    assert(fs::file_size(logPath) <= 200);
    std::ifstream in(logPath);
    std::string content((std::istreambuf_iterator<char>(in)), {});
    assert(content.find("[I] startup line 11 payload") != std::string::npos);
  }

  fs::remove_all(root);
  std::puts("Library tests passed");
}
