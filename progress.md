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
