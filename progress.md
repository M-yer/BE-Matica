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


# Verifier

# BE-Matica verify branch: progress

## 2026-12-10 build verifier (error markers)

Shipped on branch `verify` (see git log). `src/verify.{hpp,cpp}` is game-free (classify, Scanner, marker geometry), tested by
`tests/verify_test.cpp` (in `scripts/test.sh`). `hologram.cpp` `refreshPlaced()` now drives a `verify::Scanner`.

How it works
- Cell states: Missing (ghost), Correct (hidden), WrongType (red), WrongState (yellow), Extra (magenta; structure has an
  explicit air entry, world has a block). Structure-void / `-1` cells are never verified, hidden layers are not verified.
- Scan: whole shown box, 1.5 ms per frame max (batches of 128 cells), then rests 250 ms before the next sweep. Placements
  (`checkPlaced`) are checked at once. Mesh/marker rebuild from scan changes is throttled to 4/s (placements rebuild at once).
  Progress / "% built" now fills in gradually over the first sweep instead of one full check on show.
- WrongState = same block type and `easyplace::blockWithStates(palette entry, view)` (cached per palette entry) differs from the
  world's `Block*` (both untagged). Only checked when the structure entry has states; powered/unlit forms folded by `familyOf` are
  skipped. Unknown expected Block (null) counts as same.
- Missing = world block is air / water / lava / short_grass / tall_grass and not the wanted block.
- Settings (launcher page + settings.txt): `verify`, `verify_wrong`, `verify_orient`, `verify_extra`, `verify_progress`,
  `verify_fill` (0-100, default 30), `verify_outline` (0-100, default 100). Verifier off = old behaviour (same type = built, a
  wrong block keeps its ghost). Orientation markers off = same-type cells count as built, as before.
- Panel (Move tab, under Hologram / Easy Place): "Progress x / y", "Wrong block n", "Wrong orientation n", "Extra n", each
  toggleable. Markers reuse the selection overlay (fill) and selection box (outline) materials; capped at 4000 markers.

Known limits
- X-ray (see-through) toggles NOT implemented. game.hpp only exposes `LevelRendererPlayer_selectionOverlayMat` and
  `selectionBoxMat`; I found no material known to have depth test off, and did not guess offsets. TODO needs RE: find a
  no-depth material (or a state flag) in the 1.26 build, then draw markers/missing ghosts with it after the world pass.
- WrongState can false-positive on blocks with states that `fillWants` ignores (redstone power, door open, etc.) if the
  world's permutation differs from the one built from the structure's orientation wants. Device check below; the
  "Wrong orientation" toggle turns it off. If the expected Block cannot be built, `blockWithStates` returns the default
  state, which may also false-positive for non-default structure states.
- New game function wanted (not added, no signatures touched): none required. If a replaceable-block test is wanted instead of
  the name list, it needs `Block::canBeBuiltOver` / BlockLegacy replaceable flag.
- `className()` / `blockSource()` untouched.

Phone checklist (lead)
1. Show a structure, walk to it: ghosts that are already built disappear over a second or two for big ones; "Progress" in
   the panel's Move tab rises; no frame hitches (watch FPS on a large structure, 100k+ blocks).
2. Place a wrong block (e.g. cobblestone where stone is wanted): red marker with outline, ghost gone. Break it: ghost back.
3. Place stairs facing the wrong way: yellow marker. Rotate them right: marker goes, block counts as built.
4. Place a block where the structure has air (inside bounds): magenta marker. Break it: gone.
5. Easy Place a correct block: ghost vanishes immediately (pending path), no marker flash.
6. Layer filter Single/UpTo: only shown layers get markers/counts; counts change when switching layers.
7. Settings page: verifier toggle, each marker toggle, fill/outline sliders (0 hides that part), panel lines toggle; values
   persist after restart (settings.txt).
8. False positives: check doors, repeaters, redstone dust, levers, chests (blocks with extra states) are NOT yellow when
   built correctly; if they are, report which, so the compare can be limited to orientation states.
9. Markers z-fight / culling: look from inside and outside a marked cube; both windings are drawn.
10. Rotate / mirror / nudge the hologram: markers reset and rebuild with the new scan.

## Acceptance output
```
$ bash scripts/test.sh
substitute_test: ok (1174 Bedrock blocks)
all tests passed
all tests passed
itemmap_test OK
skin_test: ok
help_test OK
verify_test: ok
litematic tests passed
SKIPPED texture tests: need build/_deps (nlohmann_json-src, lunasvg-src) and the pack zip /run/media/mayer/Primary/DevTools/downloads/bedrock-samples-1.26.50.4.zip
$ ./agent-build.sh
[72/72] Linking CXX shared library libBEMatica.so (0 warnings)
Packed release/BE-Matica.levipack (757458 bytes)
```


# Capture + material list

# progress (branch capture)

## 2026-12-10 Capture + material list
Shipped (commits 48d2960, f33673f + this log):
- Capture a box to .mcstructure: Settings > Capture tab. Points by My position (feet cell), Looked-at block (last crosshair block hit, kept while the menu is open; needs Show hologram on) or typed X/Y/Z. Orange box + green/red corner cells drawn in world. Size and volume shown. Capture reads on the render thread, 3 ms per frame, saves on a background thread to the structures folder (never overwrites: name_2...), list refreshed (scanLocked).
- Cap: 512 per side, 2,000,000 cells (vanilla structure block is 64x384x64 = 1.57M; 2M cells = ~16 MB file, half the loader's 32 MB limit).
- Unloaded chunks: getBlock returns air for them (it calls BlockSource vtable getChunk(ChunkPos) and returns air on null). We call that same vtable slot (read from getBlock's own code, 1.26.66.1 = 0x148) per cell; a self-check at start (player chunk loaded, far chunk not) enables it. Unloaded cells -> "Move closer: N chunks..." and nothing saved. If the self-check fails capture still runs and the note says so.
- Block -> states: easyplace::statesOf reverses permutationFor (Block permutation index + type state map, string values via BlockState::toTag). Candidate state names = all keys in the built-in Bedrock block table. Completeness check: product of found state sizes == permutation count; otherwise noted in the result.
- Materials panel (Blocks tab): per block need (with shulker/stack breakdown) / Missing / Have, Hide done toggle, scope Whole build / Shown layers. hologram now tracks built cells in every layer (progress count and total still only shown layers). Inventory polled ~1/s on the render thread (easyplace::inventoryCounts, local player found as "LocalPlayer" in ClientInstance).
- New offset: ItemStack_count 0x22 in src/game_capture.hpp (not game.hpp). No existing sig/off edited.

Limitations: entities, container contents, waterlogging (layer 1; flowing/source water blocks are saved as blocks), block entity data (signs text, banners) not saved. States whose name is not in the Bedrock table are saved at default. Missing counts treat layer-1 blocks as never built. "Built" = same block type (as the hologram already does), states not compared. Inventory covers 36 main slots, not offhand/armor; item name for blocks is "minecraft:<block>" except itemmap::itemFor exceptions.

## Acceptance
`bash scripts/test.sh`: all pass (new tests/capture_test.cpp: capture -> saveMcstructure -> loadMcstructure round trip, unloaded chunk report, caps, materialProgress scopes; texture/glquads tests skipped as before: no deps/pack).
`./agent-build.sh`: Packed release/BE-Matica.levipack (~780 KB).

## Phone checks (lead)
1. Log "Capture: chunk slot 0x148, loaded-chunk check works" on first capture. If FAILED, report.
2. Join a world, aim at a block, open menu > Capture > Use looked-at block (point 1), stand elsewhere > Use my position (point 2): orange box + green/red cells appear; status shows size.
3. Capture a small build with stairs/slabs/logs/doors; load the saved file via the Structure list: orientation and halves correct (states read right). Check log for "has states the state list does not name".
4. Select a box partly outside render distance: expect "Move closer", no file.
5. 400x? box over the cap: error text. Big (~1M) capture: no frame stall.
6. Panel Blocks tab: Missing counts drop as you place; Hide done hides finished; Whole build vs Shown layers with layer view single; Have shows inventory counts (shows "Have ?" if LocalPlayer was not found: then the player lookup needs fixing), verify stack counts correct (count offset 0x22 unverified).
7. Toggle Show hologram off: capture still works, box hidden.

## 2026-12-11: Panel style setting (Ore UI / Minecraft / Flat), commit 44d736e
- Settings "Panel style" (Choice `panelstyle`, default Ore UI) replaces the "Minecraft-style panel" toggle. settings.txt key `panelstyle=` (0 flat, 1 minecraft, 2 oreui); old `mcstyle=` still read once.
- Ore UI look: textures generated in src/skin.cpp (`oreTexture`): panel #313233/#1E1E1F edge, buttons #5A5B5C with #48494A 2px bottom shade, active green #639D52, wells #1B1B1C; no text shadow. materials_panel.cpp uses dark ink only on the light Minecraft panel; active header icons white on Ore UI.
- Verified: `bash scripts/test.sh` pass, `./agent-build.sh` packs release/BE-Matica.levipack, `scripts/preview.sh` now also writes build/preview/*_ore.png (checked move/blocks/toast: readable).
- Not done: phone test. Next: install the levipack, Settings > Panel style > Ore UI, open the control panel (Move tab, Blocks tab/material list) and check colours, active tab, text readability; also switch to Minecraft and Flat and back, restart the game and confirm the choice persists.
- Known preview gap (pre-existing): panel_preview's `_sub` tap finds no control, so substitute*.png shows the list, not the substitute screen.

## 2026-12-13 Discord bugs (branch night/discord-bugs, not released, NOT phone-tested)
Evidence: sigscan of game.hpp: on 1.26.70.3 all match once; on 1.26.66.1 RenderLevel(+Tail), BlockLookupByName and LevelHitResult match 0 times.
So v0.2.0-beta.1 on 1.26.66 has no hologram: hologramOk_ false hides "Move hologram to me" (main.cpp publishLocked) and inWorld() is never true, so
materials_panel.cpp onTouch dropped every tap. Very likely what Hitman hit; not proven, the reporter's Minecraft version is unknown.
- Taps: panel takes them when the hook isn't installed; each tap then says which Minecraft is needed. Settings page names v0.1.3 beta 4 for 1.26.66.
- LevelHitResult and BlockSourceSetBlock are optional now (aiming / built-block detection off instead of no hologram at all).
- "Here" button in the middle of the Move pad = Move hologram to me, with a toast.
- FPS: pollInventory's 1 s throttle only counted after a first success, so a failing player lookup rescanned ClientInstance on EVERY frame (thousands of
  process_vm_readv calls). Now 1 s minimum and 1->30 s backoff; blockSource/aimRay searches back off 250 ms->4 s; find() reads fields in one call and skips
  non-pointers; mesh rebuild max ~10% of time; progress reports max 4/s. tests/identity_test.cpp: 6 tries a minute instead of ~3600. FPS on a phone not measured.
- 500 MB cap (f2f5960) is in this branch; files needing more than a third of free memory are refused with a message.
Phone checks: 1) 1.26.70: every panel button reacts, taps don't reach the game. 2) "Here" moves the hologram. 3) server with Show hologram off, then on with a big
build: compare FPS with v0.2.0-beta.1. 4) 1.26.66: panel tap shows the version message. 5) load a large file: message, no crash.


## 2026-12-15 Merged all 3 bug-fix groups (A, B, C) on `night/discord-bugs` (NOT pushed / NOT phone-tested)
- Merged fixer branches onto `night/discord-bugs`:
  - Group A (`night/bugs-A`, `476f9e1`): `BUG-01`, `BUG-02`, `BUG-03b`, `BUG-04`..`BUG-12` (panel touch/layout/fitting, off-render-thread material progress, decoded-size/volume OOM guards, shared `Structure`, 0 warnings, map art memory budget, settings parse/Ore UI sync, rolling `bematica.log`, `panel_preview` scroll fix).
  - Group B (`night/bugs-B`, `1a79ea7`, merged at `6bfa249`): `BUG-03a`, `BUG-13`..`BUG-16` (16³ spatial section culling & larger Tessellator batches, prologue-free tail fallbacks in hologram/textured, semantic static-state verifier comparison, structural BL decode & deterministic atlas cache, 1.26.70.3 `BlockSource` vtable shift + capture chunk cache).
  - Group C (`night/bugs-C`, `c20995b`, merged at `4afadc6`): `BUG-17`..`BUG-21` (1.26.70.3 `Block::mData` `0x128`→`0x130` & retryable layout calibration + repeater/bed/dripleaf orientation, deferred post-paste `PasteRecheck`, client-safe item matching & 3-pass door creative-inject + smoker facing, `serverTickDetour` init guard & vtable verification, remote server/Realms capability gating).
- Cross-group integration fix (`e17f711`): resolved `BlockSource` vtable slot conflict between Groups B and C — confirmed directly against `mcpe-1.26.70.3/libminecraftpe.so` (`BlockSource::~BlockSource` at `0xfc9c880` loads vtable `0x13e59800`; `BlockSourceSetBlock` `0xfc9fd8c` is at `0x13e59900`, i.e. slot `0x100`, shifted +8 from `0xF8` alongside `getChunk` `0x148`→`0x150`). Updated `off::BlockSource_vtSetBlock` to `0x100` in `src/game.hpp` (unblocking Easy Place orient & Paste `setBlock` on 1.26.70.3) and aligned `src/hologram.cpp` (`gSource{off::BlockSource_vtSetBlock}`, legacy `0xF8` fallback).
- Reconciled `BUGS.md` (0 `open`, 0 `partial`, 3 `fixed` host-verified: `BUG-05`/`06`/`11`, 19 `fix-untested` mapped to Phone Checks P1–P11) and `scripts/test.sh` (includes both `panel_test` and `easyplace_test`).
- Verified (all green):
  - `src/game.hpp` sigscan against `../levi-litematica/re/mcpe-1.26.70.3/libminecraftpe.so`: **41/41 unique (1/1)**; all vtable slots (`LevelHitResult` `0xA80`, `DimensionIdentity` `0x28`, `PlayerInventoryIdentity` `0x8`, `InventorySetItem` `0x68`, `ServerPlayerTick` `0xC8`, `BlockSourceGetBlock` `0x10`, `BlockSourceSetBlock` `0x100`) statically verified via `.rela.dyn`.
  - `./agent-build.sh`: 21/21 targets built with **0 warnings**, packed `release/BE-Matica.levipack` (893,337 bytes, `unzip -t` OK).
  - Full `scripts/test.sh` (with `BEMATICA_DEPS` and `NDK` set): all 16 host tests pass (`substitute_test`, `mcstructure_test`, `capture_test` 131k cells in 17 ms, `library_test` 131k blocks / 50k placed in 1 ms, `orient_test`, `itemmap_test`, `skin_test`, `help_test`, `identity_test`, `verify_test`, `easyplace_test`, `panel_test`, `litematic_test`, `texture_test` + `atlas_dump`, `glquads_test` on real Mesa GLES3, `oreui_test`, `mapart_test` 2x2 staircase + Stucki in 41 ms).
  - `scripts/preview.sh`: passed cleanly with 0 `WARN: no control _sub` warnings across Minecraft, Ore UI, and fallback previews.
- Next: install `release/BE-Matica.levipack` on test phone (MC 1.26.70.3, LeviLauncher 1.7.7) and execute Phone Checks P1–P11 in `BUGS.md`.

## 2026-12-15 Lead review of the merged branch (Claude; NOT pushed / NOT phone-tested)
- Re-verified HEAD: `./agent-build.sh` 0 warnings, levipack packed; `scripts/test.sh` (BEMATICA_DEPS + NDK set) all suites pass
  (only third-party nlohmann `-Wmaybe-uninitialized` noise in the host texture build); sigscan (`../Magnet/tools/sigscan.py
  src/game.hpp .../mcpe-1.26.70.3/libminecraftpe.so`): 41/41 match exactly once. BE-Matica has no tools/sigscan.py of its own.
- Reviewed `4de1beb..HEAD`: both merges only conflicted in BUGS.md / scripts/test.sh (no code conflict hunks). Cross-group
  `BlockSource_vtSetBlock` already reconciled in `e17f711`. Printer gating unchanged (`printer && (localWorld || printer_servers)`),
  server-thread helpers gated on `localWorld()`. Material worker: copies only shared_ptr/own state, lock order mod mu_ -> panel mu_
  consistent (panel runs its callback after releasing its lock).
- Fixed: `PasteRecheck::tick` copied the whole `hologram::placedCells()` set (every built cell, under the hologram lock) on every
  due server tick: ~800 copies of a 100k set after a big paste. Now one snapshot per pass.
- Noted, not changed: `serverTickDetour` spin-waits until the trampoline is stored (hangs instead of null-call if a hook lib ever
  returns failure after patching); hologram Block*/state caches assume block registry stays for the game lifetime (cleared on each
  full check, like the existing familyOf/clearType caches).
- PHONE-TEST.md: one ordered session (A settings/log, B local creative world: capture rig -> panel -> verifier -> Easy Place/paste
  -> textured -> large files/map art -> FPS, C remote server, D mod coexistence + restart, E optional 1.26.66) covering all 19
  fix-untested rows. Next: run it on the phone, then flip BUGS.md rows.

## 2026-12-17 Forum report #7: Redstone hologram render & button alignment (branch `fix/redstone-render`, NOT pushed / NOT phone-tested)
- Root cause:
  - In textured mode on 1.26 (`textured.cpp` / `BlockTessellator::appendTessellatedBlock`), the inventory block tessellator emits 0 vertices for non-cube/flat redstone components (dust, rails, repeaters, comparators, torches, levers, tripwire, pressure plates) and centers buttons at `(0.5, 0.5, 0.5)` so they float; meanwhile `hologram.cpp` skipped all fill quads once native textured blocks drew (`!drewTextured`).
  - In box/atlas mode, all blocks were built as full 16³ cubes occluding neighbours; `texresolve.cpp` lacked mappings for `oak_button`, `oak_pressure_plate`, `trip_wire`/`tripwire`, `redstone`/`redstone_dust`, `powered_rail`, `repeater`, `comparator`, `piston_arm_collision`, `sticky_piston_arm_collision`, powered repeater/comparator & inverted daylight detector variants, rail curves/power state, torch/lever shaft UV crops, and red tinting on grayscale redstone dust (`glquads.cpp`).
- Shipped (`42254a8`, `2765b95`, `f7bde50`):
  - `42254a8`: Added palette-local non-cube `Shape` bounds (`src/mesh.cpp`/`mesh.hpp`) — flat quads for dust/rails/pressure plates/tripwire, small flush-mounted boxes for buttons (`facing_direction` + `button_pressed_bit`), levers (`lever_direction`), floor & wall torches (`*_torch` + `torch_facing_direction`), tripwire hooks (`direction`), repeaters/comparators (2/16), and daylight detectors (6/16). Non-cube shapes do not occlude adjacent full cubes, emit exact per-shape outlines, and populate `partialQuads` per section so `src/hologram.cpp` draws them alongside native full blocks in textured mode. Updated `src/texresolve.cpp` and `src/glquads.cpp` for redstone canonical names, variants, rail/repeater/comparator orientation, shaft UV cropping, and red dust tinting.
  - `2765b95`: Checked MC 1.26.60.4 & 1.26.66.1 binaries (`RenderLevel`, `RenderLevelTail`, `BlockLookupByName`, `LevelHitResult`, `ServerPlayerTick` all match 0 times, so neither hologram nor Easy Place installs partial hooks). Fixed `src/main.cpp` so `hologram::installAsync` shows the `"This BE-Matica needs Minecraft 1.26.70"` toast immediately on install failure (in addition to panel taps) and `easyplace::installAsync` cannot overwrite the version-needed `status_` message.
  - `f7bde50`: Added `tests/redstone_test.cpp` (every redstone family produces geometry; buttons flush on all 6 facings × 4 rotations × 2 mirrors; pressed buttons; levers/torches/hooks flush & rotated/mirrored; full redstone blocks adjacent to dust keep all 6 faces), expanded `tests/texture_test.cpp` and `tests/glquads_test.cpp`, updated `scripts/test.sh` (serial shared `.o` compilation + `redstone_test`), and rendered `docs/redstone-hologram.png` offline via Mesa GLES3 + real Bedrock atlas (since `scripts/preview.sh` renders only the 2D HUD panel). Visually verified every block and flush wall/floor attachment in `docs/redstone-hologram.png`.
- Verified:
  - `LP_NUM_THREADS=1 BEMATICA_DEPS=.../BE-Matica/build/_deps NDK=.../ndk/28.2.13676358 bash scripts/test.sh`: all 17 host suites pass (`redstone_test`, `substitute_test`, `mcstructure_test`, `capture_test`, `library_test`, `orient_test`, `itemmap_test`, `skin_test`, `help_test`, `identity_test`, `verify_test`, `easyplace_test`, `panel_test`, `litematic_test`, `texture_test` + `atlas_dump`, Mesa GLES3 `glquads_test`, `oreui_test`, `mapart_test`).
  - `cmake --build build -j 1` (NDK `28.2.13676358`): 13/13 targets built with 0 warnings, `build/libBEMatica.so` (1.6 MB) linked cleanly.
- Next: Phone Check **P12** in `BUGS.md` (box + textured mode on 1.26.70.3, plus optional 1.26.60–1.26.66 toast check).
## 2026-12-17 — feat/save-log (local worktree)
- Shipped "Save log to Downloads" (`0f1a317`, `cfd7e1e`, `8e41491`, `613169b`, `e304f36`):
  - Extended rolling `FileLog` (`bematica.log` in mod data dir, rotating at 2 MiB to `.1`) with `"=== BE-Matica session start ==="` banner containing mod version, Minecraft `versionName` parsed from the mapped APK, device model, and Android release.
  - Mirrored all `pl::log::Logger` and `__android_log_print` calls across `main`, `hologram`, `easyplace`, `textured`, `glquads`, `skin`, plus toasts, panel actions, and hologram loads (file, size, block count) into `bematica.log` while keeping logcat output.
  - Added LeviLauncher menu button `Settings > Diagnostics > Save log to Downloads` (`save_log`): flushes log, exports `BE-Matica-log-YYYYMMDD-HHMMSS.txt` (unique via `fopen "wx"` with `-1`, `-2` suffix on collision) capped at 512 KiB including header, cutting at session boundaries (falling back to line-bounded newest tail if a single session exceeds 512 KiB), with mod-data fallback if Downloads is unavailable, and shows result via toast and button description.
  - Fixed a `std::vector` bounds-assertion UB in `ZipArchive::open` (`&cd[p + 46 + nameLen]` when the last central-directory entry has no extra field) found while testing `minecraftVersion()` against a real MCPE APK (`1.26.60.4`).
- Verified:
  - `BEMATICA_DEPS=../BE-Matica/build/_deps NDK=.../ndk/28.2.13676358 bash scripts/test.sh`: all host tests passed (including `library_test`, `panel_test`, `texture_test`, `glquads_test`, `oreui_test`, `mapart_test`; none skipped). Re-ran `texture_test`, `glquads_test`, `library_test` after the `zipfile.cpp` fix.
  - Offline Android NDK `arm64-v8a` Release build (`CMAKE_BUILD_PARALLEL_LEVEL=1`): `build/libBEMatica.so` (1.6M) compiled and linked cleanly with 0 warnings.
- Next: run PHONE-TEST.md A4 on phone (tap "Save log to Downloads" twice, verify Downloads attachment picker, <= 512 KB header+sessions, and fallback behavior).

## 2026-12-17 — Hitman H3/H4 (fix/hitman-1217, local only)
- `64277cd` added approximate block-actor and non-cube shapes, mesh-local empty-model caching and per-frame face coverage for both native draw paths. Uncovered faces use the existing nearest-first selection, including sections still building or outside native range. Kept two builds per frame, 32,768 faces and 4 ms submission limits.
- `9e136ce` documented BUG-23 and BUG-24 and PHONE-TEST.md B5. Phone verification pending for both.
- Offline NDK r28c arm64-v8a Release build linked `build/libBEMatica.so` for Android 28 with zero warnings (`cmake --build build -j1`).
- `CXX=clang++ LP_NUM_THREADS=1 BEMATICA_DEPS=../BE-Matica/build/_deps NDK=<SDK>/ndk/28.2.13676358 bash scripts/test.sh` passed with no skips, including fallback, redstone, panel, texture, Mesa GLES and map art. Atlas reported unreadable cake and hanging pale moss middle/tip files in the sample pack. Next, run B5 on 1.26.70.3.

## 2026-12-17 — Hitman report B (fix/hitman-1217, local only)
- Reviewed four screenshots and the SM-A146B 1.26.71.1 log. GL unavailable, 1,386 atlas textures loaded. The 191,048-block castle drew 2/312 sections in 16,230 µs, later 138/311 and 102/311. Confirmed H4 only masks submitted cells. Pending and distant faces remain eligible within box radius, 32,768 faces and the submission deadline.
- `c967552` uses alpha-weighted atlas colours per palette entry, retaining hash colours for unresolved textures and red dust at 35% plain opacity. A 4 ms cooperative deadline now spans grouping and up to two native section builds. Partial meshes retain only emitted cells. Individual game calls and final submission can extend total draw time.
- B4 mounting semantics agreed across Bedrock states and Java BlockMap. Added 576 converted button/lever cases including pressed/powered, rotations and mirrors. No facing change. Device report remains unverified.
- Full `CXX=clang++ LP_NUM_THREADS=1 BEMATICA_DEPS=../BE-Matica/build/_deps NDK=<SDK>/ndk/28.2.13676358 bash scripts/test.sh` passed without skips, including Mesa GLES. Sample atlas still reports three unreadable cake and hanging moss files. A temporary stub-clock harness checked grouping, 4,096 cells over 111 parts, replacement and cleanup. `cmake --build build -j1` linked Android 28 arm64-v8a Release with zero warnings.
- Next run PHONE-TEST.md B5 steps 4–6 on device for BUG-22, BUG-25 and BUG-26. No push or merge.

## 2026-12-20 — v0.2.3 release branch
- Merged fix/hitman-1217. Review found two problems in the new budgeted build, both fixed: split regrouping blanked native models (and could restart forever while placing), and an unknown block made its section rebuild every frame. Unknown blocks no longer retry; other retries back off 1→32 s.
- Anvils read `minecraft:cardinal_direction`; a button without a stored facing sits on the floor. fallback_test covers both.
- Not device-tested. Hitman's second-report log and screenshots stay off the public repo (local branch docs/hitman-b-private).

## 2026-12-20 — v0.2.4: half of big structures missing (BUG-27)
- Root cause, reproduced on Hitman's litematic: `kMaxQuads` 200,000 cut the mesh at X=80 of 160 (316,440 faces needed). BUG-24 was a different problem (sections still building / out of range).
- Cap 800,000 faces, draw range 96 -> 192 blocks, native meshes capped at the nearest 200,000 blocks, warning logged when the cap is hit. Regression test in fallback_test.
- Full host tests pass, arm64 build clean. Not device-tested: watch FPS and the hitch on block placement (castle mesh rebuild on the laptop 118 -> 122 ms).
- Known limit: plain box mode still draws only the nearest 32,768 faces per frame, so very big builds stay partial there. Textured mode is not affected.

## 2026-12-20 — v0.2.5 test build: placed-block models (branch `feat/world-tess`, local, NOT released, NOT device-tested)
- Textured mode used the game's inventory model (`appendTessellatedBlock`), hence floating carpets, one facing, missing rails/comparators. Now it uses `tessellateInWorld` through LevelRenderer's own BlockTessellator. Its 20^3 neighbour grid is filled with the schematic's blocks and full light, so culling and redstone follow the schematic with no world hooks.
- Grid layout is checked at runtime before writing; mismatch or a missing signature falls back to the v0.2.4 path. Four new signatures match once on 1.26.70.3 and 1.26.71.1.
- Shulkers use a stand-in (purpur / concrete). Chests, signs, beds, heads are still tinted shapes: they need block-entity rendering.
- Device check: log line "Textured world models available"; carpets on the floor, droppers facing right, rails/comparators/dust textured and connected, buttons visible, opacity, FPS and crash-free on loading a big castle.

## 2026-12-20 — v0.2.5 released
- Hitman (SM-A146B, 1.26.71.1): castle complete, placed-block models right with .mcstructure, no crash reported. Castle 21 FPS (23 before with half of it showing).
- Open: BUG-29, .litematic version of the same build shows glitches; need that file. Shulkers are a stand-in; chests, signs, beds and the sticky piston arm are still shapes.

## 2026-12-21 — v0.2.6 (branch fix/polish-026, NOT released, not device-tested)
- BUG-29 Bedrock-palette .litematic, BUG-30 blocks hidden behind see-through ones + outlines, BUG-31 paste skips air. Tests and arm64 build pass.
- mcstructure_test expected the old wrong face count (10), corrected to 11.
- Next: check on the tablet with the castle and Hitman's farm, then release. BUG-32 (item frame contents) belongs with the block-entity models work.
- Owner's tablet test of the first 0.2.6 build: buttons, rails, slime OK with Hitman's .litematic. Second 0.2.6 build adds BUG-33..37 (comparator, hopper, dropper direction, piston under dust, piston arm). Tests pass, all signatures unique on 1.26.70.3 and 1.26.71.1, not tried on a device.
- Tablet: comparators end up right every time; world saved and reopened without a crash after they were corrected (3 placements). Third 0.2.6 build (92511d2) also corrects hoppers (air placement ignores the clicked face), droppers, dispensers, barrels; not yet confirmed in the world. Next: hopper before dropper, piston under dust, look-at box over the panel buttons, then merge + release.

## 2026-12-21 — v0.2.6 released
- Owner confirmed on the tablet (1.26.71.1): .litematic farm, comparators, hoppers before droppers, droppers, piston under dust, name box beside the panel. World saves and reopens. Still unconfirmed: fast castle paste (BUG-31), blocks behind iron bars (BUG-30).
- Relaunch/test script: DevTools/tablet-test-1217/bemgo.sh [-i mcmod] [-t "x y z facing x y z"].
