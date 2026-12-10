# Minecraft Bedrock 1.26.70.3 arm64 port

## 2026-12-10

Read the porting playbook, existing ABI notes and tooling guidance. Both ELF inputs and the offline vendor tree are present. Comparing signatures and virtual tables before changing runtime discovery. Device testing belongs to the lead.

Matched ClientLevel and ServerLevel slot 0xA80 to 0xFC381EC and the concrete ServerPlayer tick slot to 0xECDBE48. The two old dispenser/dropper slot-0x280 references both lead to 0x102536E0 in the new tables. The competing candidate has only one reference. Both mapped TextureVariantWrap call sites (0xA0ECF10, 0xA0708DC) call 0xA066520. Checking constructor and renderer field layouts.

## 2026-12-10 lead review (Claude)
- All signatures match exactly once in 1.26.70.3 (sigscan). Host tests pass. Build fixed (local `isServerPlayer` bool shadowed
  the new function in runOrientJobs) → release/BE-Matica.levipack builds.
- Verified statically: LevelRenderer→LRP 0x440 (renderLevel ldr [x19,#0x440] ×6, was 0x430); LRP cameraPos 0x628 (both
  Vec3s in that block moved +8: 0x614→0x61c, 0x620→0x628), so selection materials +8 fits; ClientInstance 0x3d8 unchanged.
  HashedString = {hash, variant<std::string, string_view> at +8 (index at +0x20), lastMatch} size 0x30 — lookup's
  empty-check visits the variant via table 0x1404e7b8 (alt 0 libc++ string, alt 1 ldp x0,x1 = {ptr,len}).
- NOT verified: ItemInHandRenderer material offsets (textured only, off by default), identity sigs for Level/Dimension/
  PlayerInventory, ServerPlayerTick slot target. Needs phone: log "EasyPlace fields", first-frame camera line, Easy Place.


# Map art

## 2026-12-10 — Map art
- Read the brief and checked the mapart branch. Implementing the host generator, followed by the settings integration, host tests, procedural demo, and Android package verification.
- Implemented the palette, linear-light crop/resample, OKLab matching, three serpentine diffusion kernels, reference-row geometry, and material counts. The staircase height budget accounts for the library's 32 MiB reload limit. Connected the document picker, generator options, palette choices, and structure list refresh.
- Git staging failed because this linked worktree's real index lives in the read-only parent repository. Source edits and acceptance checks can proceed here.
- First Android build produced the arm64 package. Added the CLI, a procedural alpine lake test picture (PNG and JPEG), and synthetic checks for crop, linear-light averaging, palette overrides, gradient tone error, staircase geometry, file size and reload. Running the host suite.
- Host suite passed. The desktop 2×2 staircase/Stucki test took 47 ms. Both demo formats converted successfully. Visually checked the 256×256 staircase preview; it preserves the centered sun, ridgeline, and lake. Moved phone conversion to a single background worker to keep the settings and game callbacks responsive, and joined it during mod shutdown.

### Acceptance and handoff
- Implementation commit `e4762f3` is preserved in `build/mapart.bundle`, based on `bdd7dfc`. The linked worktree's branch ref could not advance because the parent Git directory is mounted read-only. The bundle contains the implementation and this log.
- `bash scripts/test.sh` exited 0. Its default dependency path skipped the optional texture group. Re-running that group with the configured dependency checkout passed the atlas tests. The Mesa test initially crashed under a 1 GB virtual-memory cap, then passed on llvmpipe with one worker and a 2.2 GB virtual-memory cap.
- `./agent-build.sh` (one compiler at a time) built `release/BE-Matica.levipack`; `unzip -t` verified all four entries.
- To reproduce the 2×2 demo, run `build/host-tests/mapart_cli build/mapart-demo/alpine-lake.png build/mapart-demo/alpine-lake_mapart.mcstructure build/mapart-demo/preview.png 2 2 staircase`. The JPEG also converted to a 1×1 flat structure with a 128×128 preview.
- Phone acceptance remains open: in BE-Matica, choose a picture, adjust map options, tap Create, select the generated structure, and check it on a level-zero map. Align its northwest art pixel to the map edge, with the staircase reference row one block north. In-game color fidelity and Android picker interaction have not been measured on a device.

#### Host test output

```text
src/library.cpp: In function ‘std::vector<bematica::Material> bematica::countMaterials(const Structure&)’:
src/library.cpp:68:39: warning: missing initializer for member ‘bematica::Material::was’ [-Wmissing-field-initializers]
   68 |     if (it == out.end()) out.push_back({std::move(name), perEntry[k]});
      |                          ~~~~~~~~~~~~~^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
src/library.cpp: In function ‘std::vector<bematica::Material> bematica::countMaterials(const Structure&)’:
src/library.cpp:68:39: warning: missing initializer for member ‘bematica::Material::was’ [-Wmissing-field-initializers]
   68 |     if (it == out.end()) out.push_back({std::move(name), perEntry[k]});
      |                          ~~~~~~~~~~~~~^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
src/library.cpp: In function ‘std::vector<bematica::Material> bematica::countMaterials(const Structure&)’:
src/library.cpp:68:39: warning: missing initializer for member ‘bematica::Material::was’ [-Wmissing-field-initializers]
   68 |     if (it == out.end()) out.push_back({std::move(name), perEntry[k]});
      |                          ~~~~~~~~~~~~~^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
src/library.cpp: In function ‘std::vector<bematica::Material> bematica::countMaterials(const Structure&)’:
src/library.cpp:68:39: warning: missing initializer for member ‘bematica::Material::was’ [-Wmissing-field-initializers]
   68 |     if (it == out.end()) out.push_back({std::move(name), perEntry[k]});
      |                          ~~~~~~~~~~~~~^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
substitute_test: ok (1174 Bedrock blocks)
src/library.cpp: In function ‘std::vector<bematica::Material> bematica::countMaterials(const Structure&)’:
src/library.cpp:68:39: warning: missing initializer for member ‘bematica::Material::was’ [-Wmissing-field-initializers]
   68 |     if (it == out.end()) out.push_back({std::move(name), perEntry[k]});
      |                          ~~~~~~~~~~~~~^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
all tests passed
all tests passed
itemmap_test OK
skin_test: ok
help_test OK
litematic tests passed
SKIPPED texture tests: need build/_deps (nlohmann_json-src, lunasvg-src) and the pack zip /run/media/mayer/Primary/DevTools/downloads/bedrock-samples-1.26.50.4.zip
src/library.cpp: In function ‘std::vector<bematica::Material> bematica::countMaterials(const Structure&)’:
src/library.cpp:68:39: warning: missing initializer for member ‘bematica::Material::was’ [-Wmissing-field-initializers]
   68 |     if (it == out.end()) out.push_back({std::move(name), perEntry[k]});
      |                          ~~~~~~~~~~~~~^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
Map art tests passed; 2x2 staircase + Stucki: 47 ms
src/library.cpp: In function ‘std::vector<bematica::Material> bematica::countMaterials(const Structure&)’:
src/library.cpp:68:39: warning: missing initializer for member ‘bematica::Material::was’ [-Wmissing-field-initializers]
   68 |     if (it == out.end()) out.push_back({std::move(name), perEntry[k]});
      |                          ~~~~~~~~~~~~~^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
```
