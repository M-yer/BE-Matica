# BE-Matica UI overhaul: spec (owner approved mockups 2026-12-17)

Mockups: 1-structures.png, 2-place.png, 3-materials.png, 4-hud.png (mockup.html). Visual tokens: docs/oreui-tokens.json
(from the Ore UI research branch research/oreui-page) once merged; until then the :root values in mockup.html.

## Screens
One full-screen BE-Matica screen, native C++ (no HTML), Ore UI look: light header bar (back, title, current structure + progress),
7 full-width tabs with icon + label, content over a dimmed world.
1. Structures: card grid (preview, name, size, block count, Loaded / .litematic / Map art badges, ⋯ menu: load, rename, delete with confirm),
   folder field + Change, Import file (light), Capture area (green).
2. Place: arrow pad with Here centre, Y up/down, step 1/5/16; rotate 0/90/180/270; mirror none/X/Z; origin X/Y/Z fields; lock;
   layers All/One/Up to, stepper + slider, axis Y/X/Z; auto-lock % + toggle.
3. Materials: filters Missing/All/Done, Shown layers scope, search; table block/needed/in inventory/still to get (shulkers+stacks)/⋯ substitute;
   tap row = tick; side: % built + bar, wrong block / wrong facing / extra counts; Copy shopping list.
4. Build: Easy Place, Air build, Auto-select block, Printer (+ printer on servers, per policy), Paste structure, how-it-works.
5. View: show hologram, opacity, block outlines, tinted fill, real textures (experimental), build verifier + marker opacities, look-at info.
6. Tools: Capture (corners from my position / looked-at block, name, capture, clear), Map art (picture, size, dither, palette, create).
7. Settings: panel style, remember placement, schematics folder, language, UI scale, Save log to Downloads, Help topics.
Every existing LeviLauncher menu option keeps working (the launcher page stays as a fallback and for BedrockMCP).

## Floating panel = pinned options (owner requirement)
- Every control on the full screen has a pin affordance (small pin icon in the row/button corner; long-press also works).
  Pinned controls appear on the floating dock in the world, live and fully working (same control, same state).
- Default pins: Layer up, layer N/M, Layer down, Here, Hologram, Easy Place; the Menu button (opens the full screen) is always last and not unpinnable.
- Dock: drag to move (position remembered per screen size), vertical or horizontal (auto by edge), max 10 pins; reorder by
  long-press-drag on the dock; unpin from the dock via long-press -> Unpin, or from the full screen pin icon.
- Compound controls pin as their compact form: slider -> stepper, segmented -> cycles on tap with current value shown, toggle -> green when on.
- Pins persist in config (list of control keys); unknown keys ignored on load.
- Top-left progress chip stays: structure name, bar, %, wrong count (tap = open Materials).

## Rules
- Touch targets >= 44 px at 1x; text never clipped at 1280x720 to 3200x1440; tabular numbers.
- Opening the full screen releases movement (player does not walk while the screen is open); closing restores the dock.
- No HTML/Gameface; draw with existing glquads + panel renderer; game font if the research finds a safe runtime path, else our font.
- Host tests + scripts/preview.sh renders of every tab and the dock at 3 resolutions.
