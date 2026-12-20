# BE-Matica Bug Triage (`night/discord-bugs`)

Triaged on 2026-12-14 against branch `night/discord-bugs` (`HEAD` = `d988af6`, includes `f6cd306` and `a12723d`).
Merged all three fixer branches on 2026-12-15: Group A (`476f9e1`), Group B (`1a79ea7`, merged at `6bfa249`), Group C (`c20995b`, merged at `4afadc6`), plus cross-group integration fix `e17f711` (`off::BlockSource_vtSetBlock` `0xF8`→`0x100`).
Summary across the 38 tracked bugs (`BUG-01`..`BUG-37`, incl. `BUG-03a`/`03b`): **1 `open`**, **0 `partial`**, **5 `fixed`** (`BUG-05`, `BUG-06`, `BUG-11` host-verified, `BUG-27`, `BUG-28` by a tester), **32 `fix-untested`** (awaiting device checks P1–P17).
Sources collected:
1. `progress.md` and `BRIEF-NIGHT.md` (Discord bug reports + investigation findings).
2. Public bug reports on `https://projects.1mayer.com` (BE-Matica category: `/reports/1`–`/reports/4`, read-only).
3. KB open items: `Minecraft Modding knowledge/07-Open-Items.md` and `13-Mods-Tracker.md`.

All 41 signatures in `src/game.hpp` were verified against `../levi-litematica/re/mcpe-1.26.70.3/libminecraftpe.so`: **41/41 match exactly once**. Combined branch verified with `./agent-build.sh` (0 warnings, `release/BE-Matica.levipack` 893,337 bytes), full `scripts/test.sh` (all 16 host test suites pass incl. `texture_test`, `atlas_dump`, `glquads_test`, `panel_test`, `easyplace_test`, `oreui_test`, `mapart_test`), and `scripts/preview.sh` (0 warnings).

Status legend:
- `open` — root cause still present in `night/discord-bugs`, needs fix.
- `partial` — partial fix committed, additional root-cause/gap found during triage; needs further fix + verification.
- `fix-untested` — fix committed locally, awaiting phone verification.
- `fixed` / `closed` / `obsolete` — resolved and verified in current codebase (host-only fixes in the main table, or pre-existing items with `group` = `-` below).

---

## Open & Unverified Bugs

| ID | group | source | symptom | status | fix commit | how verified |
|---|---|---|---|---|---|---|
| BUG-01 | A | `projects.1mayer.com/reports/1`, `BRIEF-NIGHT.md #1`, `progress.md` (12-13) | Control panel ignores taps and passes taps through to the game (local & multiplayer; Hitman noted the square icon still closes the panel). | fix-untested | `a12723d`, `f6cd306`, `10e4b8a` | `a12723d`/`f6cd306` fixed `!inWorld()` on version mismatch (1.26.66). `10e4b8a` fixed 1.26.70 touch-path bugs: owned `std::string` in `Control` (no dangling `const char*` on `setMaterials()`), reset stuck `activePointer_` on fresh `ACTION_DOWN` and hide/shutdown, re-lay out on HUD surface resize before hit-testing, and stop cancelling non-draggable Move tab taps on minor thumb jitter (`slop = row_*0.45`). Verified by `tests/panel_test.cpp` (`scripts/test.sh`) and Android arm64 build. Needs **Phone Check P1**. |
| BUG-02 | A | `projects.1mayer.com/reports/2`, `BRIEF-NIGHT.md #2`, `progress.md` (12-13) | "Move hologram to me" option disappeared in local & multiplayer. | fix-untested | `a12723d`, `f6cd306`, `10e4b8a` | `a12723d` added `"Here"` button in center of Move D-pad (`materials_panel.cpp`) with toast (`main.cpp:362`); `10e4b8a` sizes D-pad cell `c` to fit `"Here"` cleanly at all resolutions/DPIs. Verified in `tests/panel_test.cpp` (1280×720 & 2400×1080 across Flat / Minecraft / Ore UI) and visually in `scripts/preview.sh` (`move_ore_crop.png`, `move_crop.png`). Needs **Phone Check P2**. |
| BUG-03a | B | `projects.1mayer.com/reports/3`, `BRIEF-NIGHT.md #3`, `progress.md` (12-13) | FPS drops below 10 on servers (Amyrul) — **hologram render/scan/lookup path**. | fix-untested | `a12723d`, `1c54e73` | `1c54e73`: 16³ spatial sectioning (`MeshSection`) + nearest-first radius/budget culling (`kMaxDrawQuads=32768`, `kMaxDrawLines=24576`, `kMaxDrawUs=4000`), 8× larger Tessellator batches (`4096`/`8192` -> ≤11 batches vs ~587), color-deduped `drawQuads`, flat edge-bitset `buildMesh` (131k cells / 98k quads / 196k lines built in **18 ms** in `capture_test`), skip `blockLines` when outlines off, single-syscall `aimRay`, and `Block*`/`palette` type caches in `cellState`. Verified via `capture_test`, `mcstructure_test`, `identity_test`, arm64 build; awaiting **Phone Check P3**. |
| BUG-03b | A | `projects.1mayer.com/reports/3`, `BRIEF-NIGHT.md #3`, `progress.md` (12-13) | FPS drops below 10 on servers (Amyrul) — **render-thread material-list recompute**. | fix-untested | `9f3b750` | Moved `refreshMaterials` off the render thread onto a coalescing background worker in `main.cpp` (copies only `shared_ptr<const Structure>` and BE-Matica's own `placedCells()`, never game memory); rewrote `library.cpp` `materialProgress` to count by palette index instead of per-cell `std::string` + `std::map` lookup; skipped unchanged/hidden-tab redraws in `MaterialsPanel::setMaterials`. Host benchmark (`tests/library_test.cpp`): 131,072 blocks / 50,000 placed cells completes in **1 ms**. Needs **Phone Check P3**. |
| BUG-04 | A | `projects.1mayer.com/reports/4`, `BRIEF-NIGHT.md #4`, `progress.md` (12-13), `07-Open-Items.md` | Schematic hits file size limit (old 30 MB cap), or 500 MB cap risks Android OOM kill on low-end phones. | fix-untested | `f2f5960`, `a12723d`, `64d56ce` | `64d56ce` added decoded-size (`gunzip` cap + bounded step growth) and structure-volume (`volume * 8 <= budget`) memory guards with `std::bad_alloc` catch across `gzip.cpp`, `mcstructure.cpp`, `litematic.cpp`, `library.cpp`, and routed `importLitematicLocked` (`main.cpp`) through `loadLitematicFile`. Verified by memory-budget tests in `tests/library_test.cpp` and `tests/litematic_test.cpp`. Needs **Phone Check P4**. |
| BUG-05 | A | `07-Open-Items.md` (L10) | Hologram keeps duplicate copies of the loaded `Structure` (~4 MB+ wasted per structure; 2–3× RAM). | fixed | `23a5218` | `main.cpp` now stores `original_` and `loaded_` as `std::shared_ptr<const Structure>`, shares `original_` directly when `subs_.empty()` via `applySubstitutions()`, passes `loaded_` directly to `hologram::show()` (zero extra copies), and moves `probe` directly on `.mcstructure` import instead of re-parsing. Verified by pointer-sharing test in `tests/library_test.cpp` and Android arm64 build. |
| BUG-06 | A | `progress.md` (L39–75) | Compiler warnings `-Wmissing-field-initializers` on `Material::was` in `src/library.cpp:89`. | fixed | `a620efe` | Replaced aggregate init in `countMaterials` (`src/library.cpp`) and `DrawCommand` in `materials_panel.cpp` (`10e4b8a`). Verified 0 warnings in `scripts/test.sh` (with `-Wall -Wextra`) and 0 warnings in Android arm64 release build. |
| BUG-07 | A | `progress.md` (L24, L34) | Map art staircase height budget hardcoded to old 32 MiB limit (`mapart.cpp:134`); phone picker/alignment/color fidelity untested. | fix-untested | `a302140` | Replaced hardcoded 32 MiB limit in `src/mapart.cpp` with memory-aware budget (`availableMemory() / 6`, clamped 8–128 MiB, overridable via `Options::maxFileBytes`) and clamped `levels` to `[1, 64]` (preventing 0-level null deref on tiny budgets). Verified by `tests/mapart_test.cpp` (4×4 staircase reload + low-RAM/tiny budget checks; 2×2 Stucki 49 ms). Needs **Phone Check P10**. |
| BUG-08 | A | `07-Open-Items.md` (L176) | Any settings toggle turns itself back off; Minecraft-style panel "not working" (v0.1.3-beta.4 tester report). | fix-untested | `0fea1e0` | Added case-insensitive, trimmed `oreui::parseBool()` (`true`/`1`/`on`/`yes`) and `oreui::parsePanelStyle()` (plus legacy `mcstyle` & `\r`-stripped `settings.txt`), removed stale early `return;` on `panelstyle`/`easyplace`/`printer`/`printer_servers`/`autoselect`/`airplace` so `schemaJson_`, LeviLauncher, and Ore UI stay synced, skipped no-op publishes when `schemaJson_` is unchanged, and synced `schemaJson_` without interrupting dragged sliders (`publishLocked(false)`). Verified by `tests/oreui_test.cpp`. Needs **Phone Check P5**. |
| BUG-09 | A | `07-Open-Items.md` (L178) | No on-device log file exists; testers without USB/adb cannot send diagnostic logs. | fix-untested | `95ca711`, `e304f36` | Rolling `bematica.log` in mod data (2 MB plus .1) mirroring all mod logs, toasts, panel actions, and hologram loads. Settings > Diagnostics > Save log to Downloads exports recent whole sessions within 512 KB (unique `wx` filenames, mod-data fallback). Host coverage in `tests/library_test.cpp`. Needs **PHONE-TEST.md A4**. |
| BUG-10 | A | `07-Open-Items.md` (L134, L136–137), `progress.md` (L177–181) | Blocks list count breakdown (`5134 = 2 [shulker] + 26s + 14`) may overflow/squeeze narrow rows; Ore UI / Minecraft / Flat panel styles & APK font path (`default8.png` / `Mojangles.ttf`) untested on phone. | fix-untested | `44d736e`, `1967083`, `a5bf5f5`, `10e4b8a` | `10e4b8a` added compact/fitted width guards for Blocks row count breakdowns, Missing/Have lines, Blocks title, header progress, search box, and toasts, plus `→`/`–` pixel-font mapping in `src/skin_core.cpp`. Verified bounds in `tests/panel_test.cpp` (1280×720 & 2400×1080 across all 3 styles), `tests/skin_test.cpp`, and `scripts/preview.sh`. Needs **Phone Check P6**. |
| BUG-11 | A | `progress.md` (L182) | `panel_preview`'s `_sub` tap finds no control, so `substitute*.png` renders the block list instead of the Substitute view. | fixed | `5bb354f` | `tools/panel_preview.cpp` now drag-scrolls the Blocks list to bring `spruce_stairs` (row 3) into the 3-row viewport before tapping `_sub`. Verified `scripts/preview.sh` emits zero `WARN: no control _sub` warnings and renders the real Substitute view (`substitute_ore_crop.png`, `substitute_crop.png`). |
| BUG-12 | A | `07-Open-Items.md` (L125, L127) | Floating circular SVG cube badge (`icons::badge`) and in-panel substitution (search, Held block, Undo, persistence) never verified on phone. | fix-untested | `3f9c305`, `c302741`, `10e4b8a` | Badge toggle/drag and Substitute view (`_sub` → search → `_pick`, owned `Control` strings, `→` toast mapping) verified in `tests/panel_test.cpp` and `scripts/preview.sh`. Needs **Phone Check P6**. |
| BUG-13 | B | `07-Open-Items.md` (L109) | Mod compatibility conflict: if Connected Outlines 1.6.3 or BedrockTools loads first and hooks `Tessellator::vertex`/`begin`/`color`/`RenderMeshImmediately`/`BlockSource::getBlock`, the whole hologram fails (`"game function not found: TessellatorVertex"`). | fix-untested | `4a35eab` | Added `resolveWithPrologueFallback` (`game_identity.hpp`) to both `hologram.cpp` and `textured.cpp` with unique +16/+20 tails (all 12 tails verified **1/1 unique** on `mcpe-1.26.70.3/libminecraftpe.so`) plus `BlockRegistry` recovery at `BlockLookupByName - 12` (`adrp; add; ret`). Verified in `tests/identity_test.cpp` (simulated 16-byte hook overwrites) and arm64 build; awaiting **Phone Check P7** (mod coexistence). |
| BUG-14 | B | `progress.md` (L104–111, L126) | Build verifier `WrongState` false positives on blocks with dynamic/non-orientation states (doors `open_bit`, redstone power, levers, chests) or when `blockWithStates` falls back to default state. (X-ray no-depth markers also unimplemented; needs RE.) | fix-untested | `c916eb2` | Replaced raw `Block*` pointer comparison + `blockWithStates` fallback in `hologram.cpp` with semantic static-state comparison (`verify::statesMatch` / `isDynamicStateKey` / `hasStaticStates`) over `easyplace::statesOf`, ignoring dynamic states (`open_bit`, `redstone_signal`, `powered_bit`, `output_lit_bit`, etc.) and uncalibrated/missing states, cached per `(palette, Block*)`. Verified in `tests/verify_test.cpp` (doors, dust, levers, repeaters, comparators, chests, rotated stairs, fallback); awaiting **Phone Check P8**. |
| BUG-15 | B | `progress.md` (L16), `07-Open-Items.md` (L18–19, L125) | Textured hologram uses hardcoded 1.26.60.4 BL offsets (`0x40, 0x68, 0x8c, 0x94, 0x9c` inside `gRenderMesh + 0x4e4`) in `textured.cpp:447–460`, unverified `ItemInHandRenderer` material offsets (`0x58..0xE8`) on 1.26.70.3, and previously had stale atlas cache issues. | fix-untested | `cd8086d` | Statically verified on `mcpe-1.26.70.3/libminecraftpe.so`: all 7 `ItemInHandRenderer` material offsets (`0x58..0xE8`), `LevelRenderer_atlasTexture=0x1B8`, `ClientInstance_blockTessellator=0x628`, `itemInHandRenderer=0x650`, `ScreenContext_worldMatrixStack=0x18`, `MatrixStack` deque `+0x50/+0x68/+0x70`, `Tessellator` `+0x10/+0x18/+0x1CC/+0x210/+0x214`, and `gRenderMesh+0x4e4`. Replaced hardcoded BL offsets with structural `decodeRenderMeshTexBls()` anchored to `TessellatorEnd` & `MeshDtor` sigs (with +16 prologue-hook fallback), added view rotation/mirror to section hash, fixed `atlasTexture` error-path leak, sorted split-APK `archiveStamp`, and rejected empty cached atlases. Verified in `identity_test`, `texture_test`, `glquads_test`; awaiting **Phone Check P9**. |
| BUG-16 | B | `progress.md` (L157–174) | Capture chunk-loaded vtable slot (`chunkSlotOf`, was `0x148` on 1.26.66.1), `ItemStack_count` (`0x22` in `game_capture.hpp`), and `LocalPlayer` lookup (`Have ?` in Blocks tab) unverified on 1.26.70.3. | fix-untested | `2dee0a6`, `e17f711` | Statically verified on `mcpe-1.26.70.3/libminecraftpe.so`: `ItemStack_count=0x22` (`0xffe7f08`), `ChunkPos` `{x>>4, z>>4}` (`0x11b9034c`), `LevelHitResult` slot `0xA80`, `DimensionIdentity` slot `0x28`, `PlayerInventoryIdentity` slot `0x08`, and found **`BlockSource` vtable shifted +8** (`getChunk` `0x148`→`0x150`, `setBlock` `0xF8`→`0x100`, `getBlock` at `0x10` in both `BlockSource` vtables; `BlockSource::~BlockSource` at `0xfc9c880` loads vtable `0x13e59800`). Fixed `hologram.cpp::blockSource()` to match `getBlock` at slot `0x10` (with `0x100`/`0xF8` fallback), aligned `off::BlockSource_vtSetBlock = 0x100` in `src/game.hpp` (`e17f711`), extracted & unit-tested `decodeChunkSlot()` (`0x150` even with hooked prologue) in `identity_test`, and cached `chunkLoaded` per chunk column during capture. Verified in `identity_test` + `capture_test`; awaiting **Phone Check P11**. |
| BUG-17 | C | `07-Open-Items.md` (L73, L129–132, L145, L149, L163–168, L175) | Stairs, slabs, trapdoors, and redstone repeaters (incl. tick delay 1–4) placed with wrong/default orientation on 1.26 (both Easy Place and Paste; persisted in v0.1.3-beta.4 despite `calibrateLayout()`). | fix-untested | `d8ccc82`, `e17f711` | Statically verified on `mcpe-1.26.70.3/libminecraftpe.so`: `Block::mData` moved `0x128`→`0x130` (`PlacementDispenser` `0x10253718` & `Block::Block` `0x1037e9cc`), `BlockType_defaultState`=`0x200`, `BlockType_stateMap`=`0x1B0`, `BlockType_permutations`=`0x1E8`, `BlockState_id`=`0x8`, `BlockState_hash`=`0x18`, `BlockState::toTag`=`vt+0x10`, `Tag::getId`=`vt+0x30`, `StringTag` string at `+8` (deleting dtor `vt+8`). Fixed `game.hpp`/`easyplace.cpp` layout seeding & retryable calibration (removed permanent `call_once` trap), `defaultBlock`, Tag free, legacy state fallback (`top_slot_bit`→`minecraft:vertical_half`, `direction`→`minecraft:cardinal_direction`, `facing_direction` int↔string) without discarding valid states, MTE-safe pointer tag check, `unpowered_repeater` in `PlacementBase` (incl. `repeater_delay`), `orient.hpp` fixes for `minecraft:bed` & `small_dripleaf_block`, and `off::BlockSource_vtSetBlock = 0x100` (`e17f711`) so orient `setBlock` matches 1.26.70.3. Verified via expanded `tests/orient_test.cpp` + `./agent-build.sh`. Awaits **Phone Check P7**. |
| BUG-18 | C | `07-Open-Items.md` (L160) | Paste structure places all blocks and clears ghosts, but panel progress stays at `"0% built"` afterward. | fix-untested | `d85847f`, `e17f711` | Replaced immediate server-thread `hologram::checkPlaced()` calls in `pasteOne()` with `detail::PasteRecheck` (`easyplace.hpp`/`easyplace.cpp`): records pasted cells and runs bounded two-pass post-sync rechecks (+350 ms / +1200 ms, 128 cells/tick) only for cells not yet in `hologram::placedCells()`, cancelling cleanly if the structure/origin/view changes; `e17f711` fixed `off::BlockSource_vtSetBlock = 0x100` so server-side `pasteOne` `setBlock` succeeds on 1.26.70.3. Verified via `tests/easyplace_test.cpp` + `./agent-build.sh`. Awaits **Phone Check P7**. |
| BUG-19 | C | `07-Open-Items.md` (L77, L81–82, L101) | Door creative-inject fails even with `ItemStackFromName` (empty stack); smoker native-facing logged `"placement never reached the server"` once; `setItemOf()` checks a hardcoded 16-byte ARM64 thunk (`easyplace.cpp:562`). | fix-untested | `2f66625` | Statically verified on `mcpe-1.26.70.3/libminecraftpe.so`: `ItemStackFromName` (`0xffe4038`→`0xffe27a0`) reads thread-local `ItemRegistryManager::getItemRegistry()` (`0xfccc4e4`), so client-thread `itemNamed()` returned `nullptr` and `stackMatches()` fell through to `ItemBlockType` (null for doors/signs/buckets/repeaters), failing both matching and creative-inject verification; `wooden_door`/`spruce_door` are registered under those names; `InventorySetItem` (`0xfafedb8`) matches the exact 16-byte thunk. Fixed `stackMatches()` to match by `itemName` directly (plus non-block fallback), added 3-pass inject fallback, matched `setItemOf()` against resolved `gContainer.function` + thunk, added `lit_furnace`/`lit_blast_furnace`/`lit_smoker` to `itemmap::kPoweredForms`, raised `kFacingLife` to 3 s, and deduped `postFacing()` by cell. Verified via `tests/itemmap_test.cpp` + `./agent-build.sh`. Awaits **Phone Check P7**. |
| BUG-20 | C | `progress.md` (L16–17), `07-Open-Items.md` (L99, L107–108) | 1.26.70.3 `Level`/`Dimension`/`PlayerInventory` identity sigs and `ServerPlayerTick` slot target unverified on device; Offhand 1.0.3 detour coexistence untested; BedrockTools 1.5.10 delays server inventory sync by 16s+ (external mod conflict). | fix-untested | `bf0b4f4`, `e17f711` | Statically verified on `mcpe-1.26.70.3/libminecraftpe.so` via `.rela.dyn`: `LevelHitResult` (`0xfc381ec`) at slot `0xA80` on ClientLevel/ServerLevel vtables, `DimensionIdentity` (`0x104796cc`) at slot `0x28` (5 refs), `PlayerInventoryIdentity` (`0xfadb6c8`) at slot `0x8` (1 ref), `InventorySetItem` (`0xfafedb8`) at slot `0x68` (1 ref, `getItem` `0x40`), `ServerPlayerTick` (`0xecdbe48`) at slot `0xC8` (ServerPlayer/SimulatedPlayer only), `BlockSourceSetBlock` (`0xfc9fd8c`) at slot **`0x100`** (shifted +8 from `0xF8`; vtable base `0x13e59800` confirmed from `BlockSource::~BlockSource` at `0xfc9c880`, fixed in `e17f711`), `MoveInputComponent` lookup (`0xfaad060`), and masked-16 fallback unique 1/1 for `BuildBlock`/`BaseUseItem`/`UseItemOn`/`ServerPlayerTick` (for Offhand 1.0.3 coexistence). Fixed `serverTickDetour` hook-init race (`gServerTickOrig` spin-wait). External BedrockTools 1.5.10 16s+ server inventory sync delay remains a known third-party conflict. Awaits **Phone Check P7**. |
| BUG-21 | C | `07-Open-Items.md` (L100) | Server/Realms support: host-only Easy Place helpers (creative-inject, inventory-move, orient `setBlock`, native-facing server placement, server-side auto-sneak) do not work on remote servers/Realms. | fix-untested | `c7f3a30` | Added `detail::capabilities()` gating (`easyplace.hpp`/`easyplace.cpp`) on `localWorld()`: remote servers/Realms cleanly skip server-thread-only helpers (`queueMove`, `queueInject`, `postFacing`, `queueOrient`, server `autoSneak`, `paste`) so no jobs ever stick (unblocking legit client-side creative `BlockPickRequest` and hotbar `selectSlot` on servers, showing `"Sneak while tapping here"` on interactables, and enforcing opt-in `printer_servers`). Verified via `tests/easyplace_test.cpp` + `./agent-build.sh`. Awaits **Phone Check P3 & P7**. |
| BUG-22 | B | `BRIEF-redstone.md`, forum report #7 (hitman, Samsung A14, Android 15, MC "26.60+") | Redstone-family blocks (dust, repeaters, comparators, torches, levers, rails, tripwire, pressure plates) do not show in the hologram preview; buttons float out of alignment. | fix-untested | `42254a8`, `2765b95`, `f7bde50` | Root cause: in textured mode on 1.26 (`BlockTessellator::appendTessellatedBlock`), the inventory block model emits 0 vertices for flat/non-cube redstone blocks and centers buttons/levers/torches at `(0.5, 0.5, 0.5)` instead of mounting them on their support face, while `hologram.cpp` suppressed all fill quads once native textured blocks drew; in atlas mode, `oak_button`/`oak_pressure_plate`/`trip_wire`/`redstone_dust`/`powered_rail`/`repeater`/`comparator` lacked canonical mappings, dust lacked red tint, rails/repeaters/comparators lacked state-driven texture variants/rotations, and torch/lever sprites had transparent margins. Fixed in `42254a8` (shaped non-cube boxes & flat quads with flush mounting in `src/mesh.cpp`/`mesh.hpp`, `partialQuads` pass alongside native models in `src/hologram.cpp`, redstone texture resolution/UVs/tinting in `src/texresolve.cpp`/`glquads.cpp`), `2765b95` (immediate version-needed toast and status-race guard on MC 1.26.60–1.26.66 where `RenderLevel`/`BlockLookupByName` match 0 times), and `f7bde50` (`tests/redstone_test.cpp`, expanded `texture_test`/`glquads_test`, offline rendered `docs/redstone-hologram.png`). Verified: full `scripts/test.sh` (all 17 host suites pass incl. `redstone_test`, `texture_test`, Mesa GLES3 `glquads_test`), `cmake --build build -j 1` (0 warnings, `libBEMatica.so`), visual check of `docs/redstone-hologram.png`. Awaits **Phone Check P12**. |
| BUG-23 | B | Hitman, 2026-12-17 H3 (Samsung A14) | Brewing stands and block actors disappear in textured mode. | fix-untested | `64277cd` | Added approximate shapes for brewing stands and other non-cubes. Both native paths cache empty models by palette ID for the current mesh and leave their exposed faces available for tinted fill. See P13. |
| BUG-24 | B | Hitman, 2026-12-17 H4 (castle) | Parts of large textured builds show only outlines while sections build or leave native range. | fix-untested | `64277cd` | Only submitted models suppress box faces. Nearest-first selection counts remaining faces within the normal box radius and keeps the 32,768-face and 4 ms submission budgets. See P14. |
| BUG-25 | B | Hitman B1/B2, SM-A146B, MC 1.26.71.1 | Pink rails and comparators, yellow-green controls and solid red dust on the cached native path. | fix-untested | `c967552` | Average visible atlas texels per palette entry, prefer top then sides. Plain dust uses 35% of fill alpha. See P15. |
| BUG-26 | B | Hitman B3, same device | First cached castle draw took 16,230 µs for 2/312 sections. | fix-untested | `c967552` | Tessellation has a 4 ms cooperative deadline; grouping finishes in one frame so native models never blank out. Dense sections resume from the next cell. See P16. |
| BUG-27 | B | Hitman, 2026-12-20, v0.2.3, SM-A146B (castle 160x224x192) | Half of a large structure is missing in every style. | fixed | v0.2.4 | The mesh stopped at 200,000 faces in X order. The castle has 316,440, so everything past X=80 of 160 was never built. Cap is now 800,000 (logged when hit), range 96 to 192 blocks, native meshes limited to the nearest 200,000 blocks. See P17. |
| BUG-28 | B | Hitman, 2026-12-20, v0.2.3 | Textured mode: floating carpets, wrong facing, missing rails/comparators/buttons, flat redstone. | fixed | v0.2.5 | Inventory models replaced by placed-block models (`tessellateInWorld`). Confirmed by Hitman on SM-A146B, 1.26.71.1, with .mcstructure files. |
| BUG-29 | B | Hitman, 2026-12-20, v0.2.5 | Same build loaded as .litematic: floating buttons, upright rails, missing powered rails and slime, wrong lever. The .mcstructure is right. | fix-untested | v0.2.6 | His file holds Bedrock names and states in the Java format (data version 0). We read it as Java: 44 of 156 palette entries dropped, most states reset. Now detected and read as Bedrock. |
| BUG-30 | B | Owner, 2026-12-20, castle | Blocks missing behind iron bars, stairs, slabs, glass; full-size ghost box around bars. | fix-untested | v0.2.6 | Every non-shaped block counted as a solid cube and hid its neighbours. Castle: 15,616 more blocks drawn. Bars, panes, fences, walls, snow, carpets, slabs and ladders get their own outline. |
| BUG-31 | A | Owner, 2026-12-20, castle | Paste very slow. | fix-untested | v0.2.6 | 512 cells per tick including air; the castle's box has 6,881,280 cells, 97% air (about 11 min). Air no longer uses the block budget. |
| BUG-32 | B | Hitman, 2026-12-20 | Items inside item frames not shown. | open | | Contents are block-entity data, which the hologram does not read or draw yet. |
| BUG-33 | B | Owner, 2026-12-21, tablet | Comparators face the wrong way. | fix-untested | v0.2.6 | The direction chosen at placement does not stick for repeaters and comparators; repeaters were corrected afterwards, comparators were not (block entity). Now cleared and set fresh, as paste does. Own world only. |
| BUG-34 | B | Owner, 2026-12-21, tablet | Hoppers point the wrong way. | fix-untested | v0.2.6 | A hopper takes its direction from the clicked face; now the right face is clicked, also in the air. |
| BUG-35 | B | Found with BUG-34 | Dropper/dispenser direction not applied on 1.26.71.1. | fix-untested | v0.2.6 | The signature matched 1.26.70.3 only. |
| BUG-36 | B | Owner, 2026-12-21, tablet | Piston not placed while dust is wanted on top; printer stuck. | fix-untested | v0.2.6 | Refused dust/buttons used up all 4 tries. Blocks that need a floor wait for it, refused spots are skipped for 2 s. |
| BUG-37 | C | Owner, 2026-12-21, tablet | Piston arm wanted and auto-picked as a block. | fix-untested | v0.2.6 | The arm is drawn with its piston, hidden once that is placed, never wanted or counted. |

---

## Already Fixed / Closed / Obsolete Items (from Sources 1–3)

| ID | group | source | symptom | status | fix commit | how verified |
|---|---|---|---|---|---|---|
| BUG-F1 | - | `07-Open-Items.md` (L12) | Check `minecraft:grass_path` in converted output (Bedrock needs `dirt_path`). | fixed | pre-existing (`src/blockmap.cpp:43`) | Verified in `src/blockmap.cpp:43`: `if (name == "minecraft:grass_path") return "minecraft:dirt_path";`. |
| BUG-F2 | - | `07-Open-Items.md` (L72) | Auto-pick silently stopped after ~1 min when `MoveJob` stayed posted forever. | fixed | `cce5ddf` | Verified in `src/easyplace.cpp:589–594`: drops stale `MoveJob` after 1 s and logs client/server mismatch. |
| BUG-F3 | - | `07-Open-Items.md` (L55–62) | WAILA look-at card invisible for ghost blocks. | closed | — | Not a bug: launcher's `BE-Matica Look-at` module was toggled off; verified working on phone (2026-10-31). |
| BUG-F4 | - | `07-Open-Items.md` (L129–132) | Live-circuit `powered_repeater` / `powered_comparator` / `unlit_redstone_torch` treated as wrong block. | fixed | `substitute` branch | Verified in `itemmap.hpp:16–21` (`kPoweredForms`), `main.cpp:772` (`unpowerBlocks`), `hologram.cpp:276` (`familyOf`). |
| BUG-F5 | - | `07-Open-Items.md` (L86–90, L98) | Wall sign on barrel/chest opens container UI instead of placing. | fixed | `9c24aaa` | Auto-sneak via `useItemOn` hook + `MoveInputComponent` bit 0 verified on phone in v0.1.1 (re-check on 1.26.70.3 under BUG-20). |
| BUG-F6 | - | `07-Open-Items.md` (L98, L104) | Easy Place fails (`game function not found: BaseUseItem`) when BedrockTools/Offhand loads first. | fixed | `d084d3d` | Verified in `src/easyplace.cpp:1740–1749` (16-byte masked fallback); hologram/textured gap tracked separately in BUG-13. |
| BUG-F7 | - | `07-Open-Items.md` (L9) | Chest button visibility after loading a structure. | obsolete | `335d6ee` | Replaced by floating control panel and circular cube badge. |
| BUG-F8 | - | `07-Open-Items.md` (L8) | Rename "Show blocks" → "Show controls" and add Bedrock-style UI theme. | fixed | `44d736e`, `1967083` | `BE-Matica Controls` + Ore UI / Minecraft / Flat panel styles implemented; phone check tracked in BUG-10. |
| BUG-F9 | - | `07-Open-Items.md` (L79) | Breaking an already-built block didn't bring its ghost back. | fixed | `63da119` + `verify` | Continuous `verify::Scanner` sweep in `hologram.cpp:401–407` restores ghosts when blocks are broken. |
| BUG-F10 | - | `07-Open-Items.md` (L66) | SIGSEGV crash ~7 s after barrel orient / creative-inject (2026-10-31). | fixed | `1f26923`–`a116b42` | Replaced unsafe barrel `setBlock` swap with `PlacementBarrel` native-facing hook; verified no crash on phone (2026-11-01). |

---

## Phone Verification Steps (for Bugs Requiring Device Testing)

Do not guess or mark phone-only checks passed without executing these on the test phone (Infinix X670, MC 1.26.70.3, LeviLauncher 1.7.7) and reading `adb logcat -s BE-Matica`:

- **P1 (BUG-01 — Panel taps on 1.26.70 & 1.26.66)**:
  1. On MC 1.26.70.3, join a local world AND a multiplayer server. Open the control panel.
  2. Tap every Move tab button (arrows, Here, Y up/down, Rotate, Mirror, Layer `<`/`>`/`All`, Hologram, Easy Place) and Blocks tab controls (Hide done, Whole build/Shown layers, row tick, `⋯` substitute, collapse, lock, gear, cube badge).
  3. Confirm every tap activates the panel control and **zero** taps pass through to punch/place blocks or move the camera in-game.
  4. On MC 1.26.66 (if available), confirm tapping any panel button shows the version toast naming MC 1.26.70 instead of silently falling through.
- **P2 (BUG-02 — "Move hologram to me" / "Here")**:
  1. In both local and multiplayer worlds, stand away from the hologram and tap `"Here"` in the center of the Move D-pad.
  2. Confirm toast `"Hologram moved to you"` appears and the hologram corner moves to player feet.
  3. Open LeviLauncher mod menu → BE-Matica → confirm `"Move hologram to me"` button is present and moves the hologram when unlocked (and toasts `"Placement is locked"` when locked).
- **P3 (BUG-03a, BUG-03b, BUG-21 — Server FPS)**:
  1. Join a multiplayer server with a large schematic (100k+ blocks). Record FPS with Show hologram OFF, then Show hologram ON (box mode), while walking and placing blocks.
  2. Compare against v0.2.0-beta.1 baseline; confirm FPS stays playable (no <10 FPS drop, no periodic 250 ms/1 s hitches from material list refreshes or failed inventory lookups).
  3. Confirm no crashes or stuck Easy Place jobs on a remote server.
- **P4 (BUG-04 — Large schematic / OOM guard)**:
  1. Load a >30 MB `.mcstructure` / `.litematic` schematic: confirm it loads cleanly without hitting the old 30 MB cap.
  2. Attempt to load an oversized or highly compressed schematic exceeding available RAM budget: confirm clear error message is shown instead of Android killing the game.
- **P5 (BUG-08, BUG-09 — Settings toggles & on-device log file)**:
  1. Open BE-Matica settings (both LeviLauncher mod menu and Ore UI menu if LeviDDUI is loaded). Toggle every boolean setting (`hologram`, `textured`, `easyplace`, `airplace`, `autoselect`, `printer`, `outlines`, `fill`, `verify*`, `lookat`) and switch `Panel style` (`Ore UI` → `Minecraft` → `Flat` → `Ore UI`).
  2. Close and reopen the menu, then restart Minecraft: confirm **no toggle flips itself back off** and every choice persists in `settings.txt`.
  3. Confirm on-device log file is written next to `settings.txt` with startup, hook, and layout lines.
- **P6 (BUG-10, BUG-12 — Panel skin, badge, Blocks list, substitution)**:
  1. Inspect Move tab, Blocks tab (with 5000+ block counts showing shulker+stack breakdown), and toast across `Ore UI`, `Minecraft`, and `Flat` styles. Check readability, degree glyph `°`, active tab/button colors, and zero clipped/overlapping text.
  2. Drag and tap the circular cube badge; verify panel hides/shows.
  3. Tap `⋯` on a Blocks row, search with keyboard, pick a replacement, test `Held block` (swallows exactly one tap), test `Undo`, restart game, confirm substitution persists.
- **P7 (BUG-13, BUG-17, BUG-18, BUG-19, BUG-20 — Orientation, repeater delay, paste progress, creative-inject, 1.26.70 hooks & mod coexistence)**:
  1. Join a local creative world (both standalone and alongside Connected Outlines 1.6.3 / Offhand 1.0.3 if installed). Check logcat for `EasyPlace fields`, `EasyPlace layout: perms ...`, and zero `-> default state` / `game function not found` errors.
  2. Load a structure containing stairs (normal + upside-down), slabs (top + bottom), trapdoors (all facings + open), doors, wall signs on barrels, smokers/barrels/dispensers, and repeaters (delays 1–4) + comparators. Test rotated (`+90°`) and mirrored.
  3. Test Easy Place on each block type (including door creative-inject and wall sign on barrel without manual sneak): confirm correct orientation, repeater delay, and zero container-open on barrel.
  4. Tap `Paste structure`: confirm blocks place with correct orientations AND panel progress updates to ~100% built (not stuck at `0% built`).
- **P8 (BUG-14 — Verifier markers & false positives)**:
  1. Place a wrong block → red marker; wrong stair facing → yellow marker; extra block in structure air → magenta marker.
  2. Build correct doors (open & closed), repeaters, redstone dust, levers, and chests: confirm **no false yellow `WrongState` markers**.
- **P9 (BUG-15 — Textured hologram)**:
  1. Enable `Real block textures (experimental)`. Check logcat for `Textured cached meshes available` and `Textured material entity_alphablend`.
  2. Confirm ghost blocks render with proper textures, real orientations/states (not default), ghost opacity, and stable FPS; toggle off cleanly.
- **P10 (BUG-07 — Map art)**:
  1. Choose a picture in Settings → Map art, set 2×2 staircase, tap Create, load the generated `.mcstructure`, and inspect on a level-0 map (NW pixel aligned to map edge, staircase reference row 1 block north).
- **P11 (BUG-16 — Capture & Blocks `Have` counts)**:
  1. In a world, set Capture point 1 (`Use looked-at block`) and point 2 (`Use my position`); verify orange box + green/red corners, logcat `"Capture: chunk slot ..., loaded-chunk check works"`.
  2. Capture a build with stairs/slabs/logs/doors and reload it: confirm states preserved; test partial selection outside render distance (`Move closer`, no file saved).
  3. Open Blocks tab and confirm `Have N` matches real inventory stack counts (not `Have ?` and not wrong stack counts).
- **P12 (BUG-22 — Redstone hologram rendering & flush attachments)**:
  1. Load a schematic containing redstone dust, powered/unpowered repeaters & comparators, floor & wall redstone/copper/regular torches, wall/floor/ceiling buttons (stone & oak) and levers, pressure plates, rails (straight/curved/powered/detector/activator), tripwire + hooks, daylight detectors, pistons, and observers.
  2. Check both box mode and `Real block textures (experimental)` mode, plus rotated (`+90°`) and mirrored views: confirm every redstone component is visible and buttons, levers, wall torches, and tripwire hooks sit flush against their support faces without floating.
  3. On MC 1.26.60–1.26.66 (if available): confirm startup and panel taps show `"This BE-Matica needs Minecraft 1.26.70"` toast and Settings keeps the version-needed status message.
- **P13 (BUG-23)** — Run PHONE-TEST.md B5 step 2 with nearby full blocks for comparison.
- **P14 (BUG-24)** — Run PHONE-TEST.md B5 step 3 during cache warm-up and while crossing the native radius.
- **P15 (BUG-25 and BUG-22 follow-up)** — Run PHONE-TEST.md B5 steps 4–5. B4 floating buttons did not reproduce in host geometry. Java BlockMap and Bedrock agree on outward facing. No direction reversal was applied.
- **P16 (BUG-26)** — Run PHONE-TEST.md B5 step 6. Record cold and steady timings separately. Game calls already in progress can finish after the deadline.
- **P17 (BUG-27)** — Load Hitman's castle in textured mode: both halves appear, compare FPS and placement hitching with v0.2.3.

---

## File List Per Group

Assigned so all `.cpp` files are **completely disjoint** across Groups A, B, and C to allow conflict-free parallel work.

### Group A — UI, Control Panel, Settings, Skins, File/Memory Loaders & Preview
**Bugs**: `BUG-01`, `BUG-02`, `BUG-03b`, `BUG-04`, `BUG-05`, `BUG-06`, `BUG-07`, `BUG-08`, `BUG-09`, `BUG-10`, `BUG-11`, `BUG-12`
**Files**:
- `src/main.cpp`
- `src/materials_panel.cpp`, `src/materials_panel.hpp`
- `src/oreui.cpp`, `src/oreui.hpp`
- `src/skin.cpp`, `src/skin.hpp`, `src/skin_core.cpp`, `src/skin_core.hpp`
- `src/icons.cpp`, `src/icons.hpp`
- `src/library.cpp`, `src/library.hpp`
- `src/mcstructure.cpp`, `src/mcstructure.hpp`
- `src/litematic.cpp`, `src/litematic.hpp`
- `src/gzip.cpp`, `src/gzip.hpp`
- `src/mapart.cpp`, `src/mapart.hpp`
- `tools/panel_preview.cpp`
- `tests/library_test.cpp`, `tests/mcstructure_test.cpp`, `tests/litematic_test.cpp`, `tests/mapart_test.cpp`, `tests/oreui_test.cpp`, `tests/skin_test.cpp` (plus new panel touch/memory host tests)

### Group B — Hologram Renderer, Hook Fallbacks, Verifier, Textured Mode & Capture
**Bugs**: `BUG-03a`, `BUG-13`, `BUG-14`, `BUG-15`, `BUG-16`
**Files**:
- `src/hologram.cpp`, `src/hologram.hpp`
- `src/game_identity.hpp`
- `src/mesh.cpp`, `src/mesh.hpp`
- `src/verify.cpp`, `src/verify.hpp`
- `src/textured.cpp`, `src/textured.hpp`
- `src/atlas.cpp`, `src/atlas.hpp`
- `src/texresolve.cpp`, `src/texresolve.hpp`
- `src/glquads.cpp`, `src/glquads.hpp`
- `src/capture.cpp`, `src/capture.hpp`
- `src/game_capture.hpp`
- `tests/identity_test.cpp`, `tests/verify_test.cpp`, `tests/texture_test.cpp`, `tests/capture_test.cpp`, `tests/glquads_test.cpp`

### Group C — Easy Place, Block Orientation, Paste, Auto-Pick & Placement Hooks
**Bugs**: `BUG-17`, `BUG-18`, `BUG-19`, `BUG-20`, `BUG-21`
**Files**:
- `src/easyplace.cpp`, `src/easyplace.hpp`
- `src/orient.hpp`
- `src/itemmap.hpp`
- `src/game.hpp`
- `tests/orient_test.cpp`, `tests/itemmap_test.cpp` (plus new easyplace/paste host tests)

### Shared / Coordination Notes (Reconciled on Merge)
- `src/game.hpp` + `src/hologram.cpp`: reconciled `off::BlockSource_vtSetBlock = 0x100` on 1.26.70.3 (`e17f711`, fixing Group C's stale `0xF8` that would have failed orient/paste `BlockSource::setBlock` checks).
- `src/hologram.hpp`: Group C (`BUG-18`) used existing `hologram::placedCells()` and `hologram::checkPlaced()` cleanly with zero signature conflicts.
- `scripts/test.sh`: merged both Group A (`panel_test`) and Group C (`easyplace_test`) entries cleanly (`4afadc6`).

---

## After polish: performance (owner, 2026-12-20: polish the mod first, then do these)

Goal: BE-Matica into the Hall of Fame.

- **View culling:** `textured.cpp` `drawCached` draws every section within 192 blocks, also those behind the camera. Tablet (Adreno 610), castle 191,048 blocks: 350 of 449 sections, about 6.5 ms per frame, 44 FPS facing mostly away from it (89 in the empty world). Skip sections outside the view frustum. Little gain with the whole build in view.
- **Other optimizations:** fewer draw calls for far sections, then building sections off the render thread.
- Measure with `DevTools/tablet-test-1217/bemtest.sh` before and after.
