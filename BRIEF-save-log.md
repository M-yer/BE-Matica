# Brief: "Save log to Downloads" button for BE-Matica (branch feat/save-log, this worktree only)
Owner wants testers to send the log of their session. Today BE-Matica only logs to logcat (__android_log_print/vprint).
Model it on Wyvern (our own code, same license; copy freely): ../Wyvern/src/loader/log.cpp (file log, 2 MB rotation, flush)
and ../Wyvern/src/loader/diagnostics.cpp saveLog() (header with device/Android/MC/mod version + log, written to the public
Downloads folder with fopen "wx" and a timestamped name, fallback to the mod data dir).
1. Session log file in the mod data dir: every existing log call also appends a timestamped line to bematica.log
   (keep logcat output). Write "=== BE-Matica session start ===" with mod version, MC version, device model, Android version.
   Rotate at 2 MB (.1). Thread-safe, never crash on I/O errors.
2. LeviLauncher menu (pl::modmenu in src/main.cpp): button "Save log to Downloads". On tap: flush, write
   BE-Matica-log-YYYYMMDD-HHMMSS.txt = header + ONLY the newest sessions that fit in 512 KB (newest last, cut at a session
   boundary) so it can be attached to Discord; show a toast/status with the file name or the error.
   Testers must never need a file manager or config edits.
3. Also log useful context: hologram load (file, size, block count), errors already reported via toasts, panel actions.
4. Host test for the log tail/session-boundary logic and filename uniqueness.
Acceptance: scripts/test.sh passes (texture tests may skip: say so), NDK build OK
(NDK=/run/media/mayer/Primary/Mayer Factory/Tools/android-sdk/ndk/28.2.13676358; if the git submodule step fails, configure/build with cmake directly, CMAKE_BUILD_PARALLEL_LEVEL=1),
progress.md updated. Small commits. Do NOT push, merge, post or message anyone.
