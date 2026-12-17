# Hitman bug report, Discord #BE-Matica, 2026-12-17 15:12/15:14 (v0.2.1, Samsung A14, textured mode)

Text: "Redstone and its item still doesn't show. And button placement not good. Brewing stand not visible.
Half structure visible. See I've given the actual build and its holoprint both ss above."

Screenshots (this folder): 153759/153901 redstone wire "Not placed" in verifier but no hologram; 153853 buttons float
beside the path; 154051/154104/154111 the real build (brewing stands, redstone, buttons) for comparison; 153914 levers/
buttons dark and misplaced; 154019 big castle: far part shows only blue outlines, no faces.

| # | Symptom | Cause | Status |
|---|---|---|---|
| H1 | Redstone wire/repeaters/torches invisible | BUG-22, fixed in 42254a8 (main, after v0.2.1) | needs release |
| H2 | Buttons/levers float | BUG-22 flush mounting, same commit | needs release |
| H3 | Brewing stand invisible | not in mesh.cpp shapeOf -> treated as full cube -> no partial fill; native inventory model emits 0 verts | open |
| H4 | Half structure (far faces missing, outlines only) | textured mode sets partialOnly, so box faces are skipped everywhere; native section cache only built a few per frame and capped at kCachedRadius 96; sections not yet built/outside draw nothing | open |
