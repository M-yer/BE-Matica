# Research spike: how the game renders Ore UI, so BE-Matica can draw the SAME look natively in C++ (no HTML)
Owner: "look into the Minecraft code and see how Ore UI is rendered, then bundle that in our UI .cpp, faster than HTML."
Our drawn panel today: src/materials_panel.cpp + tools/panel_preview.cpp + scripts/preview.sh (styles Flat / Minecraft / Ore UI look-alike
using measured colours from KB "Minecraft Modding knowledge/12-LHolo-Competition.md"). src/oreui.cpp = DDUI server-style forms (separate).
Clean-room: use ONLY the game (1.26.70.3 libminecraftpe.so + its APK assets) and public docs. Never read/copy LHolo or Déesse UI.
Decompile: /run/media/mayer/Primary/DevTools/ghidra-q70/q 'sym X' | 'decomp A' | 'xrefs A' | 'callers A' | 'asm A N' | 'name A NAME'
(do not stop it; no other JVM; RAM tight). APK/assets location: see KB 00-INDEX.md + 03 porting playbook (re/ folders under levi-litematica).
Answer with addresses/evidence:
1. Render pipeline: Gameface (Coherent) layout + Renoir -> which RenderDragon/bgfx views/materials/shaders draw Ore UI; how text is
   drawn (font files, SDF/bitmap atlas, which font: Mojangles/Noto), how 9-slice/rounded rects/shadows are produced.
2. Where the look is defined: the hbui CSS/JS bundles + image assets in the APK. Extract the exact design tokens actually used by
   real Ore UI screens (colours, border/shadow sizes, font sizes/line heights, paddings, button/toggle/slider/dropdown/tab metrics,
   pressed/hover states, scrollbars, focus ring). Put them in docs/oreui-tokens.json (facts/measurements only, no copied art).
3. Which game assets (fonts, textures) a native mod can LOAD AT RUNTIME from the installed game (path/API, e.g. game's resource
   loader or font renderer) so we use the player's own copy instead of shipping Mojang files. Can we call the game's own font/text
   renderer (e.g. the one JSON UI / the HUD uses) from our panel's render hook? Give signatures/addresses.
4. Performance: Gameface cost vs our native quads; confirm native drawing is cheaper.
5. Concrete implementation plan for a native "Ore UI kit" in our panel: primitives (panel, header, button, toggle, slider, tabs,
   dropdown, scroll, text) driven by the tokens + game font, and how to verify pixel parity (side-by-side preview vs a real Ore UI screenshot).
Write docs/OREUI-NATIVE-RESEARCH.md (+ docs/oreui-tokens.json). Commit only docs. No builds, no product code. Do not push, merge, post or send.
