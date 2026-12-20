# BE-Matica phone test: `fix/hitman-1217` (22 fix-untested rows in BUGS.md)

One session, in this order. Phone: Infinix X670, MC 1.26.70.3, LeviLauncher 1.7.7. Build: `release/BE-Matica.levipack`.
Keep a log running the whole time: `adb logcat -s BE-Matica > bm.log`. Mark each line PASS/FAIL with a one-line note.
A FAIL never blocks the next step unless it says STOP.

## A. Install + settings (BUG-08, BUG-09) — no world needed
1. Import the levipack, enable BE-Matica only (no other mods yet). Launch MC.
   PASS: log has `BE-Matica ... enabled (built ..., target MC 1.26.70...)` and `HUD surface WxH`.
2. Mod menu > BE-Matica: toggle each boolean once (hologram, textured, easyplace, airplace, autoselect, printer,
   printer_servers, outlines, fill, verify*, lookat). Switch Panel style Ore UI -> Minecraft -> Flat -> Ore UI.
   Close and reopen the menu. PASS: every toggle shows what you set, none flipped back.
3. Set a known pattern (e.g. easyplace ON, airplace OFF, printer OFF, textured OFF, panel style Minecraft). Force-stop MC
   and relaunch. PASS: same pattern; `settings.txt` shows it (`adb shell cat .../BE-Matica/settings.txt`).
4. In BE-Matica > Settings > Diagnostics, tap **Save log to Downloads** twice. PASS: the button reports two distinct
   filenames and both appear in the attachment picker's Downloads list. Check the newest report is at most 512 KB
   including the device, Android, Minecraft and mod versions. Check the session marker, startup, HUD surface and hook
   lines, then repeat after loading a hologram and moving it from the panel. With Downloads unavailable, check for a
   clear fallback location or save error. (BUG-09)
5. Set panel style back to Ore UI. Leave printer OFF and printer_servers OFF for the rest.

## B. Local creative world (flat, cheats on) — most checks
Open a new flat creative world. PASS: log `Hologram hooks installed`, `EasyPlace layout: perms +0x... data +0x130 ...`
(data must read +0x130), and no `game function not found`.

### B1. Capture a test rig (BUG-16)
1. Build a small rig (~10x4x10): oak stairs (4 facings + upside-down), slabs (top + bottom), trapdoors (4 facings, one
   open), oak + spruce doors (one open), a barrel with a wall sign on it, smoker, dispenser facing up, repeaters set to
   delay 1/2/3/4, a comparator, a lever, redstone dust, a chest, logs on all 3 axes.
2. Settings > Capture: aim at one corner > `Use looked-at block`; stand at the opposite corner > `Use my position`.
   PASS: orange box with green/red corner cells; size text right; log `Capture: chunk slot 0x150, loaded-chunk check works`.
3. Name it `rig`, Capture. PASS: file saved, appears in the Structure list.
4. Set point 2 ~300 blocks away (type X/Z). PASS: `Move closer ...`, no file saved.

### B2. Load + panel (BUG-01, BUG-02, BUG-10, BUG-12, BUG-05)
1. Load `rig`, then fly 20 blocks away. Open the control panel.
2. Tap every Move tab control: 4 arrows, Here, Y up/down, Rotate, Mirror, Layer `<` `>` `All`, Hologram, Easy Place.
   Blocks tab: Hide done, Whole build/Shown layers, row tick, `⋯`, collapse, lock, gear, cube badge.
   PASS: each tap acts; zero taps punch/place/turn the camera behind the panel. (BUG-01)
3. Tap `Here`. PASS: toast `Hologram moved to you`, hologram corner at your feet. Lock, tap `Here` again:
   `Placement is locked`. Unlock. Mod menu `Move hologram to me` does the same. (BUG-02)
4. Switch panel style Ore UI / Minecraft / Flat, look at Move tab, Blocks tab, a toast in each: no clipped or
   overlapping text, `°` shows, active tab colored. Rotate 90 so the header shows the degree. (BUG-10)
5. Drag the cube badge, tap it: panel hides and shows. `⋯` on a row > type in search > pick a block: toast `a → b`,
   row marked `*`. `Held block` (hold an item, swallows exactly one tap). `Undo`. Redo a substitution, restart MC
   later in step D and check it persists. (BUG-12)

### B3. Verifier + Have counts (BUG-14, BUG-16)
1. Tap `Here` so the hologram overlaps the original rig exactly (or move it onto the rig with arrows).
   PASS: rig cells go built; progress near 100%; **no yellow marker** on doors (open/closed), repeaters, dust,
   lever, comparator, chest. Stairs/slabs/trapdoors states match (capture kept them).
2. Break one stair and place it facing wrong: yellow. Replace a block with dirt: red. Put a block in a cell that
   should be air: magenta. Break a built block: its ghost comes back.
3. Blocks tab: `Have N` shows real numbers (not `Have ?`), matches the hotbar/inventory stack counts.

### B4. Easy Place + paste (BUG-17, BUG-18, BUG-19, BUG-20, BUG-21 local half)
1. Move the hologram to empty ground next to the rig. Easy Place ON, empty hotbar except a few slots.
2. Easy Place every block type. PASS: right facing/half on stairs, slabs, trapdoors; repeater delays 1-4 kept;
   door appears via creative-inject (no empty-stack failure); wall sign on the barrel places without opening it;
   smoker faces right (no `placement never reached the server`). Grep log for `-> default state`: expect none.
3. Repeat 2 for a few blocks with Rotate +90 and Mirror on.
4. Move the hologram to fresh ground, mod menu `Paste structure`. PASS: `Pasting...` then `Pasted N blocks`;
   orientations right; panel progress climbs to ~100% within ~2 s (not stuck at `0% built`). Log `paste done: ...
   0 failed`. Try a 100k+ structure paste too: no long freeze after it finishes. (BUG-18)

### B5. Textured hologram (BUG-15, BUG-22, BUG-23, BUG-24, BUG-25, BUG-26)
1. Settings: `Real block textures (experimental)` ON. PASS: log `Textured cached meshes ...` and
   `Textured material entity_alphablend ...`; ghosts show real textures with real facing (stairs/slabs not default);
   FPS stable while walking. Toggle OFF: back to plain boxes, no crash.
2. With textures ON, load stone beside brewing stands, hoppers, signs, banners, skulls, beds and chests.
   Rotate, mirror and switch layers. Check that each ghost has visible faces, stone stays textured, and no
   extra box covers it. Turn textures OFF and compare the approximate shapes. Also run BUGS.md P12 for redstone.
3. Re-enable textures. Load a sparse build spanning 120+ blocks at an origin offset from the 16-block grid.
   Watch the first frames, then walk toward and away from a landmark about 100 blocks away. Within box range,
   pending and out-of-native-range sections should show tinted faces until their textures appear. Check for
   gaps, stale blocks or double fill after a move. Confirm stable FPS. Normal box distance and face limits apply.
4. On 1.26.71.1 with textures on, confirm the atlas loaded and the log says `Textured path: cached section meshes`.
   In Slime Farm V2 compare golden rails, dust, comparators, levers and buttons side by side. Expect gold/brown
   rails, grey comparators, wood or stone controls and translucent red dust. Raise opacity to 100% and confirm
   the surface under dust still shows through. Compare with plain fill after switching textures off.
5. Load equivalent .mcstructure and .litematic button and lever fixtures with full support blocks on all six
   faces. Inspect edge-on, including pressed buttons, then rotate and mirror. Check for a gap or wrong support
   in both render modes. If reproduced, save the file, coordinates, view transform and a side screenshot.
6. Cold-load the 191,048-block Castlevania castle with textures on. Save the first cached draw time and later
   section counts. Compare against 16,230 µs on the SM-A146B. The 4 ms deadline covers grouping and building,
   while the logged draw includes native submission. Initial zero native sections are OK if box faces show.
   Move and rotate during warm-up. Check for a stall, duplicated parts or permanently missing nearby sections.

### B6. Large file + map art (BUG-04, BUG-07)
1. Load a >30 MB schematic (push to `BE-Matica/structures`). PASS: loads (or a clear `not enough free memory ...`
   message), never a crash.
2. Load a crafted huge-volume file (e.g. 10k x 384 x 10k litematic, a few KB gzip). PASS: `not enough free memory
   for this ...` message, game stays alive.
3. Settings > Map art: pick a photo, 2x2, staircase, Create, load the `.mcstructure`. PASS: builds; on a level-0 map
   the NW pixel sits on the map edge, reference row is 1 block north.

### B7. FPS, local (BUG-03a, BUG-03b)
1. Load a 100k+ block structure. Note FPS with hologram OFF, then ON (box mode), walking and placing for 1 minute.
   PASS: stays playable, no periodic hitch every 0.25-1 s.

## C. Multiplayer server (BUG-01, BUG-02, BUG-03, BUG-21)
Join a remote server (not hosted on this phone). Printer and printer_servers stay OFF.
1. Repeat B2 steps 2-3 quickly. PASS: panel takes every tap; `Here` works.
2. Load the 100k+ structure, compare FPS hologram OFF vs ON with v0.2.0-beta.1 numbers. PASS: no drop below 10 FPS.
3. Easy Place a few blocks. PASS: hotbar select and creative pick work, `Sneak while tapping here` shows on a barrel,
   nothing hangs, no stuck jobs, no inventory-move / inject / paste attempted (log). Mod menu `Paste structure` refuses.
4. Printer stays inactive on the server while printer_servers is OFF.

## D. Mod coexistence + restart (BUG-13, BUG-20)
1. Enable Connected Outlines 1.6.3, BedrockTools and Offhand 1.0.3 so they load **before** BE-Matica. Relaunch.
   PASS: no `game function not found`; hologram and Easy Place still work in the local world (repeat B4 step 2 for
   one stair and one door). BedrockTools' slow inventory sync is a known third-party issue, not a FAIL.
2. Confirm the substitution from B2.5 survived the restart.

## E. Optional: MC 1.26.66
1. Tap any panel button. PASS: toast naming the needed MC version (1.26.70), no silent fall-through.

When done: send `bm.log` + the PASS/FAIL list; update BUGS.md rows to `fixed` or back to `open`.
