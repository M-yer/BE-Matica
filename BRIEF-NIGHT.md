# Brief: fix the bugs users reported on Discord (v0.2.0-beta.1, MC 1.26.70, Android, LeviLauncher)
Branch night/discord-bugs (from oreui). Read README, progress.md and src first. KB: "/run/media/mayer/Primary/Mayer Factory/Minecraft Modding knowledge/" (00-INDEX, 02, 04, 06).
1. CONTROL PANEL IGNORES TAPS, tap goes to the game instead (local AND multiplayer; "latest version unusable"; the square icon still closes the panel).
   Compare input handling v0.1.1 / a586c77 / oreui. Find the root cause (touch hook signature or struct offsets on 1.26.70? hit-test scaling?
   input consumed by the game first? material-list/Ore UI changes?). Fix at the root, for every panel and menu that takes taps.
2. "MOVE HOLOGRAM TO ME" OPTION IS GONE. Find when/why it disappeared; put it back somewhere obvious (Move tab), same behaviour as before.
3. FPS DROPS BELOW 10 ON SERVERS (Amyrul). Profile by reading: per-frame work, block lookups, rebuilds on chunk/block updates, verifier/material scans,
   inventory polling, locks on the render thread. Cap per-frame cost (time budget), skip work when nothing changed, add a cheap benchmark test. Give before/after numbers.
4. SIZE LIMIT: confirm the 500 MB change is in this branch and can't exhaust a phone's RAM (clear error instead of a crash).
Rules: client-side legit requests only; printer/autoplace stays singleplayer or per-server opt-in; clean-room (reference/lholo* is off limits: don't open or copy it);
never name the competitor in code, commits or docs. Laptop overheats: `nice`, -j4, one build at a time. No push, no release, no phone/adb commands.
Accept: `bash scripts/test.sh` passes with a regression test for 1-3 where testable off-device; `./agent-build.sh` packs the levipack.
Log in progress.md: root cause with file:line, what is proven vs. only likely without a phone, and exact phone checks. Commit per fix.
