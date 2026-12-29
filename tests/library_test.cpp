// findStructures: subfolders, depth cap, hidden folders, first folder wins on a name clash.
#include "library.hpp"

#include <cassert>
#include <chrono>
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
    log.open(logPath, "test", 200);
    for (int i = 0; i < 12; ++i) log.write('I', "startup line " + std::to_string(i) + " payload");
    log.close();
    assert(fs::exists(logPath));
    assert(fs::exists(root / "bematica.log.1"));
    assert(fs::file_size(logPath) <= 200);
    std::ifstream in(logPath);
    std::string content((std::istreambuf_iterator<char>(in)), {});
    assert(content.find("[I] startup line 11 payload") != std::string::npos);
  }

  // Export whole recent sessions, including one split across a rotation and an oversized single session.
  {
    bematica::FileLog log;
    const auto path = own / "bematica.log";
    log.open(path, "discarded");
    log.write('I', std::string(512 * 1024, 'x'));
    log.write('I', "oversized tail line");
    const auto bigResult = log.save(dl, 999999999);
    assert(bigResult.starts_with("Saved to Downloads: BE-Matica-log-"));
    {
      const auto bigName = bigResult.substr(bigResult.find("BE-Matica-log-"));
      std::ifstream in(dl / bigName);
      std::string content((std::istreambuf_iterator<char>(in)), {});
      assert(content.size() <= 512 * 1024 && content.starts_with("discarded"));
      assert(content.find("truncated to fit 512 KB") != std::string::npos);
      assert(content.ends_with("[I] oversized tail line\n"));
    }
    log.open(path, "previous");
    log.write('W', "previous warning");
    log.open(path, "latest");
    log.write('I', "last line");
    const auto result = log.save(dl, 1000000000);
    assert(result.starts_with("Saved to Downloads: BE-Matica-log-"));
    const auto name = result.substr(result.find("BE-Matica-log-"));
    assert(name.size() == sizeof("BE-Matica-log-YYYYMMDD-HHMMSS.txt") - 1);
    log.write('I', "after snapshot");
    assert(log.save(dl, 1000000000).ends_with(name.substr(0, name.size() - 4) + "-1.txt"));
    assert(log.save(dl, 1000000000).ends_with(name.substr(0, name.size() - 4) + "-2.txt"));
    std::ifstream in(dl / name);
    std::string content((std::istreambuf_iterator<char>(in)), {});
    assert(content.size() <= 512 * 1024 && content.starts_with("latest"));
    assert(content.find("xxx") == std::string::npos);
    assert(content.find("=== BE-Matica session start ===\nprevious") != std::string::npos);
    assert(content.find("previous warning") < content.find("last line"));
    assert(content.ends_with("[I] last line\n"));
    assert(log.save(dl / "missing", 1000000000).starts_with("Downloads unavailable. Saved in BE-Matica data: "));
    assert(fs::exists(own / name));

    log.open(root / "split.log", "split", 160);
    log.write('I', std::string(70, 'a'));
    log.write('I', "after rotation");
    assert(fs::exists(root / "split.log.1"));
    const auto splitResult = log.save(own, 123);
    assert(splitResult.starts_with("Saved to Downloads: BE-Matica-log-"));
    {
      const auto splitName = splitResult.substr(splitResult.find("BE-Matica-log-"));
      std::ifstream sin(own / splitName);
      std::string sc((std::istreambuf_iterator<char>(sin)), {});
      assert(sc.find("=== BE-Matica session start ===\nsplit\n") != std::string::npos);
      assert(sc.find("after rotation") != std::string::npos);
    }

    // Fresh file whose session banner is larger than maxBytes still opens and writes cleanly.
    log.open(root / "tiny.log", std::string(200, 'd'), 128);
    log.write('I', "tiny ok");
    assert(fs::exists(root / "tiny.log"));
    log.close();
    assert(log.save(dl).starts_with("Cannot"));
  }

  // Benchmark & correctness of materialProgress on a 131k-block structure with 50k placed cells (BUG-03b).
  {
    bematica::Structure large;
    large.size = {128, 16, 64};  // 131,072 cells
    const char *blocks[] = {"minecraft:stone", "minecraft:oak_planks", "minecraft:cobblestone", "minecraft:oak_stairs",
                            "minecraft:spruce_planks", "minecraft:glass", "minecraft:bricks", "minecraft:deepslate"};
    for (const char *b : blocks) large.palette.push_back({b, bematica::nbt::makeCompound(), 18168865});
    large.layers[0].resize(large.volume());
    large.layers[1].assign(large.volume(), -1);
    for (size_t i = 0; i < large.volume(); ++i) large.layers[0][i] = static_cast<int32_t>(i % 8);
    std::unordered_set<uint64_t> placed;
    placed.reserve(50000);
    const std::array<int, 3> origin{100, 64, -50};
    for (int x = 0; x < 128 && placed.size() < 50000; ++x)
      for (int y = 0; y < 16 && placed.size() < 50000; ++y)
        for (int z = 0; z < 64 && placed.size() < 50000; ++z)
          placed.insert(bematica::packWorld(origin[0] + x, origin[1] + y, origin[2] + z));
    const std::map<std::string, size_t> inv{{"minecraft:stone", 512}, {"minecraft:oak_planks", 64}};
    bematica::View view;
    const auto t0 = std::chrono::steady_clock::now();
    const auto allMats = bematica::materialProgress(large, origin, view, false, placed, &inv);
    const auto msAll = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    assert(allMats.size() == 8);
    size_t sumCount = 0, sumMissing = 0;
    for (const auto &m : allMats) {
      sumCount += m.count;
      sumMissing += m.missing;
      assert(m.haveKnown);
      if (m.name == "stone") assert(m.have == 512);
    }
    assert(sumCount == 131072 && sumMissing == 131072 - 50000);
    view.layers = bematica::View::Layers::Single;
    view.layer = 3;
    const auto layerMats = bematica::materialProgress(large, origin, view, true, placed, &inv);
    size_t layerCount = 0;
    for (const auto &m : layerMats) layerCount += m.count;
    assert(layerCount == 128 * 64);
    std::printf("materialProgress 131k blocks / 50k placed: %lld ms\n", static_cast<long long>(msAll));
    assert(msAll < 200);
  }

  // File management: only real structure files inside the roots.
  {
    const fs::path mroot = root / "manage", out = root / "outside";
    touch(mroot / "own" / "a.mcstructure");
    touch(mroot / "own" / "sub" / "b.litematic");
    touch(mroot / "own" / "taken.mcstructure");
    touch(mroot / "own" / "notes.txt");
    touch(out / "secret.mcstructure");
    std::error_code ec;
    fs::create_directory_symlink(out, mroot / "own" / "link");
    fs::create_symlink(out / "secret.mcstructure", mroot / "own" / "ln.mcstructure");
    const std::vector<fs::path> roots{mroot / "own"};
    fs::path got;
    std::string err;
    assert(bematica::checkStructurePath(mroot / "own" / "a.mcstructure", roots, got, err));
    assert(!bematica::checkStructurePath(mroot / "own" / "sub" / ".." / ".." / "own" / "a.mcstructure", roots, got, err));
    assert(!bematica::checkStructurePath(out / "secret.mcstructure", roots, got, err));            // absolute, outside
    assert(!bematica::checkStructurePath(mroot / "own" / "link" / "secret.mcstructure", roots, got, err));  // symlinked folder
    assert(!bematica::checkStructurePath(mroot / "own" / "ln.mcstructure", roots, got, err));      // symlinked file
    assert(!bematica::checkStructurePath(mroot / "own" / "notes.txt", roots, got, err));           // not a structure
    assert(!bematica::checkStructurePath(mroot / "own", roots, got, err));                         // the root itself
    assert(!bematica::checkStructurePath(mroot / "own" / "missing.mcstructure", roots, got, err));
    assert(!bematica::checkStructurePath(mroot / "own" / "a.mcstructure", {}, got, err));

    const auto a = mroot / "own" / "a.mcstructure";
    for (const char *bad : {"", "../x", "x/y", "x\\y", "/abs", "..", ".hidden", "a..b", ".mcstructure"})
      assert(!bematica::renameStructure(a, bad, roots, got, err));
    assert(!bematica::renameStructure(a, "taken", roots, got, err) && fs::exists(a));       // never overwrites
    assert(!bematica::renameStructure(a, "taken.mcstructure", roots, got, err));
    assert(!bematica::renameStructure(out / "secret.mcstructure", "x", roots, got, err) && fs::exists(out / "secret.mcstructure"));
    assert(bematica::renameStructure(a, "house", roots, got, err));                        // extension kept
    assert(got == mroot / "own" / "house.mcstructure" && fs::exists(got) && !fs::exists(a));
    assert(bematica::renameStructure(mroot / "own" / "sub" / "b.litematic", "c.litematic", roots, got, err));
    assert(got == mroot / "own" / "sub" / "c.litematic");                                  // stays in its folder

    assert(!bematica::deleteStructure(out / "secret.mcstructure", roots, err) && fs::exists(out / "secret.mcstructure"));
    assert(!bematica::deleteStructure(mroot / "own" / "ln.mcstructure", roots, err) && fs::exists(out / "secret.mcstructure"));
    assert(!bematica::deleteStructure(mroot / "own" / "notes.txt", roots, err) && fs::exists(mroot / "own" / "notes.txt"));
    assert(bematica::deleteStructure(mroot / "own" / "house.mcstructure", roots, err));
    assert(!fs::exists(mroot / "own" / "house.mcstructure"));
    assert(!bematica::deleteStructure(mroot / "own" / "house.mcstructure", roots, err));   // already gone
  }

  fs::remove_all(root);
  std::puts("Library tests passed");
}
