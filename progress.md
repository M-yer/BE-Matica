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
