# Brief: Hitman 12-17 report (H3, H4). Read docs/bug-reports/2026-12-17-hitman/REPORT.md + screenshots there.
Branch fix/hitman-1217 (worktree). Do not push/merge.

H3 brewing stand (and its class): any block whose native textured model emits 0 vertices must still show.
In src/textured.cpp the per-block path already measures positions before/after gAppend; record blocks/palette ids that
emit 0 vertices (cache per palette id) and in the section builder too; expose them so hologram.cpp draws box/shape fill
for them. Also add shapes in mesh.cpp shapeOf for common non-cube blocks: brewing_stand, hopper, cauldron, flower_pot,
lantern/soul_lantern, chain, end_rod, candles, anvil, bell, grindstone, lectern, enchanting_table, signs, banners, skulls,
beds, chests/ender_chest/trapped_chest (block actors, BlockTessellator draws nothing for them). Box approximations are fine.
H4 half structure: in textured mode, sections that are not drawn natively this frame (not built yet, or beyond
kCachedRadius) must fall back to box faces (the normal selectVisibleSections path) instead of nothing. Keep the BUG-03a
perf budgets (kMaxDrawQuads, kMaxDrawUs). Consider raising section builds per frame only if cheap.
Acceptance: scripts/test.sh all pass (add a test for the 0-vertex fallback set and new shapes), arm64 build 0 warnings,
update BUGS.md (BUG-23 brewing/block-actor invisible, BUG-24 far sections missing in textured mode), PHONE-TEST.md step,
progress.md entry with commit hashes.
