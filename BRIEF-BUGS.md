# Brief: fix and test all BE-Matica bugs (owner 12-14, Gemini)
Branch: night/discord-bugs (already has f6cd306 / a12723d fixes). Work here only.
Bug sources, collect them all into BUGS.md (one row each: source, symptom, status, fix commit, how verified):
1. progress.md and BRIEF-NIGHT.md in this folder (Discord bug list + findings).
2. Public bug reports on https://projects.1mayer.com (BE-Matica category, read-only browsing; do not post or sign in).
3. KB open items: "/run/media/mayer/Primary/Mayer Factory/Minecraft Modding knowledge/07-Open-Items.md" and 13-Mods-Tracker.md.
Rules: read AGENTS.md + CONTRIBUTING.md first. Also read ~/.claude/skills/bedrock-modding/SKILL.md (hard rules: every
signature must match exactly once on ../levi-litematica/re/mcpe-1.26.70.3/libminecraftpe.so, game memory only on
game thread, printer only singleplayer/no-AC servers, clean-room - never use LHolo code).
Fix each bug at the root cause; add a host test per fix where possible. Build with ./agent-build.sh, run all tests.
Bugs that need the phone to reproduce: write exact phone test steps in BUGS.md instead of guessing.
Commit per fix on night/discord-bugs. No push, no adb, no deploy, no forum posts. Dated progress.md entry at the end.
