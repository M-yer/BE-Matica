# Research spike (NO product code): runtime patching of Ore UI (hbui) JS/HTML/CSS from a native mod
Tip from a LeviLauncher contributor: "If you want to modify Ore UI, just modify it: grab the .js, .html and .css from the APK
/assets/assets/gui/dist/hbui". Goal: a native mod (our .so via LeviLauncher preload) serves PATCHED versions of those files at
runtime, without shipping Mojang's files: we ship only our own small JS/CSS injection (or a patch), applied on load.
Use only the game (1.26.70.3 libminecraftpe.so + APK assets) and public Coherent Gameface docs. Do not copy other people's mods.
Decompile: /run/media/mayer/Primary/DevTools/ghidra-q70/q ('sym','decomp','xrefs','callers','asm','name'); strings via `strings -t x`
on Personal Projects/levi-litematica/re/mcpe-1.26.70.3/libminecraftpe.so (+0x100000 for Ghidra). Don't stop the server. Find the APK
copy under levi-litematica/re/ (or report where one is) and list hbui files (router/index html, main bundle, inbox/news screen chunks).
Answer with addresses + evidence:
1. How Gameface loads hbui resources: AAssetManager_open/AAsset_read, a coui:// / file resource handler class (Coherent
   ResourceHandler::OnResourceRequest-like), or the game's own file system layer. The single best hook point to replace the bytes of
   a requested file (by path) or append a <script> to index.html.
2. Can injected JS register new routes/screens and talk to native code (facets/engine.call/trigger names the game uses; how native
   registers a facet) so a page can call our mod (e.g. bematica:openPanel) and read data?
3. Concrete minimal PoC plan: (a) add a "BE-Matica" button to the pause/settings screen that calls our native function,
   (b) add a "BE-Matica News" category to the Inbox screen fed from our data (compare with branch research/inbox doc if present).
4. Version fragility (hashed chunk names per game version), crash safety, and fallback when the patch target isn't found.
Write docs/HBUI-INJECT-RESEARCH.md, commit only that doc. No builds. Do not push, merge, post or send anything.
