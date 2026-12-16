# Brief: forum report #7 "Redstone doesn't show" (branch fix/redstone-render, this worktree only)
Report (hitman, Samsung A14, Android 15, "latest" mod, MC "26.60+"): "Redstone or any redstone related block doesn't show.
And buttons are out of alignment (they are floating)." This is about the HOLOGRAM preview of a loaded schematic.
1. Find why redstone-family blocks (redstone_wire/dust, repeater, comparator, torches, lever, buttons, pressure plates,
   observer, piston, rails, tripwire, etc.) are missing from the hologram mesh: read src/mesh.cpp, src/textured.cpp,
   src/texresolve*, src/hologram.cpp, src/atlas.cpp, itemmap/orient. Likely: non-full-cube/flat models skipped,
   unresolved textures dropped, or the "powered/unpowered" name forms not mapped.
2. Render them: flat quads for dust/rails/pressure plates, small boxes for buttons/levers/torches/repeaters/comparators,
   correct attachment (buttons and levers on the face given by facing_direction / lever_direction; wall torches on walls),
   so nothing floats. Reuse existing mesh helpers; no new dependencies.
3. Add host tests (tests/) covering: each family produces geometry; button on each facing sits flush against its support face.
4. Use scripts/preview.sh (if it renders the hologram offline) to produce a PNG of a small redstone test structure and save it in docs/.
5. Also check what happens on MC 1.26.60/66 (reporter may be on an older game): the mod should show the version-needed toast, not misbehave.
Acceptance: scripts/test.sh all pass (texture tests may skip if the sample pack is missing: say so), NDK build OK
(NDK=/run/media/mayer/Primary/Mayer Factory/Tools/android-sdk/ndk/28.2.13676358; run cmake --build build directly if the submodule step fails),
progress.md + BUGS.md updated. Small commits. Do NOT push, merge, post or message anyone.
