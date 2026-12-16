# Research spike (NO product code): put BE-Matica's menu in a REAL Ore UI (Gameface) page, clean-room
Context (KB "Minecraft Modding knowledge/12-LHolo-Competition.md"): competitor LHolo ships a resource pack with
hbui/<name>.html + JS, and its native code exposes data/actions to the page through Gameface "facets" (e.g. lholo:settings).
Clean-room rule: do NOT read, decompile or copy LHolo code or assets. Use ONLY the game itself (1.26.70.3) and public docs.
Decompile access: /run/media/mayer/Primary/DevTools/ghidra-q70/q 'sym X' | 'decomp A' | 'xrefs A' | 'callers A' | 'asm A N' | 'name A NAME'
(fully analysed libminecraftpe.so 1.26.70.3; do not stop the server; no other JVM, RAM is tight). The APK's hbui/ assets: find the
installed APK via the KB (00-INDEX.md / porting playbook) or ask in the report where to get it.
Answer with addresses + evidence:
1. How the game loads hbui pages/routes (router, route table, how a URL like /some-route maps to an html file), and whether a
   resource pack can ADD a new page (not edit existing ones) — what file layout, manifest/capabilities, pack type.
2. How facets are registered in native code (facet registry / data binding names, the C++ types involved, how JS reads a facet
   and calls actions back), and the smallest hook a native mod needs to register its own facet "bematica:*" with read + action.
3. How to open our page from native code (push a route/screen) and from the pause menu.
4. Lifetime/threading rules (UI thread vs client tick), failure modes (page missing -> fallback to our drawn panel).
5. Recommendation + work estimate + risks, and a minimal proof-of-concept plan (one page with a toggle bound to one setting).
Write docs/OREUI-PAGE-RESEARCH.md. Commit only that doc. Do not push, merge, post or send anything.
