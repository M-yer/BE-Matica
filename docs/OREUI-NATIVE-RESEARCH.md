# Native Ore UI Rendering Research (Minecraft Bedrock 1.26.70.3)

**Goal:** Determine how Minecraft Bedrock renders Ore UI internally, extract its exact visual design tokens clean-room from the game's own assets, and design a native C++ "Ore UI kit" for BE-Matica's overlay panel (`src/materials_panel.cpp` + `src/skin.cpp`) that achieves pixel parity with real Ore UI at a fraction of HTML/Gameface's cost.

**Clean-room scope & inspected artifacts:**
- **Binary:** Minecraft Bedrock Android arm64 `1.26.70.3` `libminecraftpe.so` (all ELF virtual addresses below are unbased ELF vaddrs; Ghidra `FUN_` names equal ELF vaddr `+ 0x100000`).
- **Asset pack:** Minecraft Bedrock `split_install_pack.apk` (`1.26.60.4` local split pack containing `assets/assets/gui/dist/hbui/`, `assets/assets/renderer/materials/`, `assets/assets/shaders/glsl/`, and `assets/assets/fonts/`). Note: webpack content-hash suffixes on `hbui/` filenames rotate between game builds, so runtime loaders must match by prefix/glob rather than hardcoded hashes.
- **No third-party mods inspected.** Companion token sheet: [`docs/oreui-tokens.json`](oreui-tokens.json) (measurements and color values only, no copied Mojang art or fonts).

---

## 1. How Minecraft Renders Ore UI (Render Pipeline)

### 1.1 End-to-End Call Chain (Gameface → Renoir → RenderDragon → bgfx)

Ore UI is a React/Solid web app (`assets/assets/gui/dist/hbui/{index,gameplay}.html`) running inside **Coherent Gameface** (`cohtml::*` + embedded **V8** JS engine + **Renoir** 2D graphics library), bridged into Mojang's **RenderDragon / bgfx** frame builder through a custom `renoir::RendererBackend` subclass:

1. **Tick / JS / DOM / Layout:**
   - `OreUI::Library::update(double)` (`0x8cbb590`, `OreUILibrary.cpp`, profiler tag `"OreUI Library - update"`) drives the Gameface system update (`cohtml::System`/`View::Advance`: V8 script execution, DOM mutations, CSS cascade, Flexbox layout, Renoir frontend display list recording).
   - Resource fetches (`ui://hbui/...`, resource packs) run asynchronously on `"Gameface Resource Thread"` (`0x1edec09`) via `OreUI::RegisteredResourceHandler::_requestPackResource` (`OreUIRegisteredResourceHandler.cpp`).
2. **Scene Render & Renoir Backend Translation:**
   - `OreUI::Scene::render(ScreenContext&, const FrameRenderObject&)` (`0x8c5475c`, `OreUIScene.cpp`, profiler tag `"Ore UI Scene - Render"`) invokes `(*(this + 0x48))->vtable[+0x30](screenContext)` to paint the active Coherent `ViewRenderer`.
   - Renoir flushes its command stream into Minecraft's `renoir::RendererBackend` implementation (**vtable `0x13ab0d70`**, 45 virtual slots):
     - Slot 0 (`+0x00`, `0x93700b4`): destructor
     - Slot 2 (`+0x10`, `0x9370324`): `FillCaps` — advertises `MaxTextureWidth = MaxTextureHeight = 8192` (`0x2000`), `128` constant-buffer registers (`0x80`), and a shader-type remapping table.
     - Slot 6 (`+0x30`, `0x937067c`): `CreatePipelineState` — maps Renoir `ShaderType` + blend/color-mask state into a RenderDragon material index (`0..8`, stored in `uStack_7c`).
     - Slot 26 (`+0xd0`, `0x93735b4`): `ExecuteRendering` — iterates Renoir backend commands, accumulates `0x1a0`-byte RenderDragon draw items in `this + 0x388..0x390`, and flushes each render-target pass through `0x9374d4c`.
     - Slot 27 (`+0xd8`, `0x9375618`): `ExecuteResourceCommands` — creates/updates/destroys textures, render targets (`"Gameface target"`, `"RenoirScratchLayerTexture"`, `"Gameface depth"`), vertex/index buffers (`"Gameface vertex buffer"`, `"Gameface index buffer"`), and glyph atlases.
3. **RenderDragon FrameBuilder → bgfx Submission:**
   - Flush helper `0x9374d4c` resolves the material pointer via `0x936f828` (using the 9-entry table below), constructs a `mce::framebuilder::RenderUIGamefaceDescription`, and inserts it into `BgfxFrameBuilder` via vtable `0x13f7c0b0` slot `+0x380` = **`0x11819f20`** (`BgfxFrameBuilder::insert<RenderUIGamefaceDescription>`, profiler tag `"FrameBuilder - Insert UI"`).
   - `0x11819f20` forwards to variant dispatcher `0x11899340` → table `0x13f7e558[0]` = **`0x118e7f10`**, which encodes bgfx blend/stencil state, binds `Data_VS[128]` / `Data_PS[128]` / `UVTransform[5]` and up to 5 texture samplers (`s_txBuffer..s_txBuffer4`), and appends the draw packets into the RenderDragon UI bgfx view.

### 1.2 The 9 Gameface RenderDragon Materials & Shaders

`CreatePipelineState` (`0x937067c`) maps Renoir `ShaderType` values to indices `0..8`. `0x936f828` resolves index `0..8` through a **PC-relative int32 string table at ELF `0x2533548`** (lengths at `0x2533570`) to compiled `RenderDragon.CompiledMaterialDefinition` files (`assets/assets/renderer/materials/Gameface*.material.bin`, ESSL 310 on Android):

| Index | Renoir `ShaderType` (`0x937067c`) | Material Name (`0x2533548`) | `.material.bin` Size | Uniforms / Samplers | Purpose |
|---:|---:|---|---:|---|---|
| `0` | default | `Gameface/Standard` (`0x1edfd12`) | 27,948 B | `Data_VS[128]`, `Data_PS[128]`, `UVTransform[5]`, `s_txBuffer[0..4]` | Solid fills, textures, 9-slice `border-image`, SDF & bitmap text, simple masks |
| `1` | `0x1d` | `Gameface/StandardRare` (`0x20e5235`) | 74,809 B | `Data_VS[128]`, `Data_PS[128]`, `UVTransform[5]`, `s_txBuffer[0..4]` | CSS filters, Gaussian blurs, drop-shadows, color matrices, complex rounded effects |
| `2` | `0x09` | `Gameface/Stencil` (`0x205c04e`) | 8,731 B | `Data_VS[128]`, `Data_PS[128]`, `UVTransform[5]`, `s_txBuffer[0..2]` | Stencil clip writes (`overflow: hidden`, clip paths) |
| `3` | `0x1e` | `Gameface/StencilRare` (`0x221b912`) | 75,044 B | `Data_VS[128]`, `Data_PS[128]`, `UVTransform[5]`, `s_txBuffer[0..4]` | Rare clip-mask shapes into stencil |
| `4` | `0x0d` | `Gameface/StencilPath` (`0x22edd43`) | 4,896 B | `Data_VS[128]`, `Data_PS[128]`, `UVTransform[5]` | Vector path stencil writes (instancing off) |
| `5` | `0x1f` | `Gameface/ClearQuad` (`0x214d136`) | 1,612 B | none | Full-quad RT / stencil clear |
| `6` | `0x20` | `Gameface/Renoir` (`0x1f281ae`) | 6,503 B | `Data_VS[128]`, `Data_PS[128]`, `UVTransform[5]`, `s_txBuffer[0..2]` | Linear/radial/conic gradients (2-pt, 3-pt, LUT texture) + mask (`hb_renoir.{vertex,fragment}`) |
| `7` | `0x2f` | `Gameface/Path` (`0x21b63b3`) | 5,529 B | `u_model[4]`, `Data_VS[128]`, `Data_PS[128]`, `UVTransform[5]` | Tessellated SVG / vector paths |
| `8` | `0x34` | `Gameface/TexturesWithColorMix` (`0x207da16`) | 20,147 B | `Data_VS[128]`, `Data_PS[128]`, `UVTransform[5]`, `s_txBuffer[0..1]` | CSS `mix-blend-mode` compositing |

By contrast, Bedrock's native JSON UI / HUD uses six tiny RenderDragon materials: `UI/Base` (1,309 B), `UI/Fill` (1,298 B), `UI/Sprite` (11,096 B), `UI/Text` (21,989 B), `UI/Blit` (1,597 B), and `UI/Glint` (3,209 B).

### 1.3 How Ore UI Draws Text

Ore UI defines **21 `@font-face` declarations** in `index-*.css` / `gameplay-*.css` loading fonts from `ui://hbui/fonts/`:
- **Display / UI fonts (pixel Minecraft faces):**
  - `Minecraft Ten v2` (`Minecraft-Ten-*.otf`, CFF OpenType) — large headings (`--fontsHeading`), SDF enabled.
  - `Minecraft Five v2` (`Minecraft-Five-*.otf` + Bold) — subheadings (`--fontsSubHeading`), SDF enabled. `Minecraft Five v3` (`MinecraftFiveV3-*.ttf`) sets `coh-font-sdf: off`.
  - `Minecraft Seven v2` (`Minecraft-Seven-*.otf`, CFF OpenType) — primary UI control font (`--fontsUi`, buttons, tabs, dropdowns, text fields), SDF enabled.
  - `Minecraft Seven Pixel Perfect` (`Minecraft-Seven-Pixel-Perfect-{Regular,Bold,Italic}-*.otf`) — explicitly sets **`coh-font-sdf: off`** so glyphs rasterize crisp 1:1 into a bitmap atlas instead of SDF smoothing.
- **Body / international fallback stack:**
  - `Noto Sans` (`NotoSansMerged-Regular-*.ttf` 5.4 MiB + Bold/Italic/BoldItalic) followed by locale-ordered `NotoSans{SC,TC,JP,KR,Arabic,Mongolian,Syriac,TamilSupplement}` (`--localeSpecificNotoSansFonts`).
- **Renoir glyph rasterization pipeline:**
  - Embedded FreeType (`renoir::ThirdParty::FT_*`) extracts glyph outlines/bitmaps.
  - For SDF fonts (`Minecraft Seven v2`, `Minecraft Ten v2`, `Noto Sans`), **`renoir::GlyphDrawer::DrawSDFGlyphs`** (`0x63e4324`, profiler `"Coherent_DrawSDFGlyphs"`) generates/uploads SDF glyph tiles into Renoir's GPU glyph atlas and draws textured quads through `Gameface/Standard`.
  - For `coh-font-sdf: off` fonts, **`renoir::GlyphDrawer::SubmitGlyphImagesToGPU_Backend`** (`0x63e8240`, `"Coherent_SubmitGlyphs"`) uploads rasterized alpha bitmaps to the glyph atlas and draws crisp point-sampled quads.
  - Note: Real Ore UI text has **`text-shadow: none`** on controls (unlike legacy JSON UI / Minecraft HUD).

### 1.4 How 9-Slice, Rounded Rects, and Shadows Are Produced

Two key empirical findings from inspecting all 678 KiB of Ore UI CSS and all 1,204 PNGs in `hbui/assets/`:
1. **Zero rounded corners (`border-radius` count in `index-*.css` = `0`).** Real Ore UI is strictly sharp 90° pixel geometry. (BE-Matica's current `bevel()` in `src/skin.cpp` drops corner pixels and the flat fallback uses rounded rects; real Ore UI never rounds corners.)
2. **9-slice pixel strips + pure CSS solid ledges (no blurred drop shadows):**
   - Pressable buttons, tabs, text fields, and focus brackets use CSS `border-image` referencing tiny **3×3, 5×5, 5×7, or 7×9 pixel-art PNGs** packed into two sprite atlases listed in `atlas.json` (`menus-atlas-*.png` 334×268 with 126 entries; `gameplay-atlas-*.png` 650×597 with 277 entries), rendered with `image-rendering: pixelated` via `Gameface/Standard`.
   - Every single one of those PNGs is **100% axis-aligned solid-color strips** derived from a simple algebraic shading formula in `index-*.js` (`Cj = zl({id:"vanilla", ...})`):
     - Outer border: `1 unit` (`0.2rem`) solid `#1e1e1f` (disabled: `#58585a`).
     - Inner specular bevel: `1 unit` (`0.2rem`) top/left (`background` composited with `specular.top`, e.g. `rgba(255,255,255,0.2)`) and bottom/right (`specular.bottom`, e.g. `rgba(255,255,255,0.1)`). Example: `#3c8527` + 20% white = `#639d52` top, + 10% white = `#50913d` bottom — matching `pressable_elevated_primary_default.png` byte-for-byte!
     - 3D elevated bottom ledge ("shadow"): `2 units` (`0.4rem`) solid darker color (`#1d4d13` green, `#313233` neutral, `#58585a` secondary, `#ad1d1d` red) inside the bottom border. On press, the 2-unit ledge collapses to `0` and the button shifts down `0.4rem` (`margin-top: 0.4rem; padding-bottom: 0`).
     - Panel / header cast shadow: crisp `rgba(0, 0, 0, 0.25)` strip (`dropShadow`), not a Gaussian blur.
     - Focus ring: `1 unit` (`0.2rem`) `#ffffff` outer border outside the `#1e1e1f` outline (`#000000` on light `neutral20` surfaces), or `box-shadow: 0 0 0 0.2rem rgba(255,255,255,0.8)`.

**Implication for native C++:** Because Ore UI chrome has zero curves, zero noise textures, and zero Gaussian shadows, **every Ore UI surface can be drawn with 5–7 axis-aligned `RectFilled` calls** — pixel-identical to the 9-slice PNGs, with **zero texture memory** and zero bitmap-scaling artifacts.

---

## 2. Where the Look Is Defined & Extracted Design Tokens

The complete Ore UI visual system lives in `assets/assets/gui/dist/hbui/`:
- `menus-theme-*.css` (63.6 KiB, 965 CSS custom properties in `.menus`, 81 in `.menus .realms`, 12 in `.menus .neutral90`) — typography scale, spacing scale, and `border-image` slice/width variables.
- `gameplay-theme-*.css` (141.4 KiB, 2,656 CSS custom properties) — in-game container/HUD themes (crafting, furnace, shulker, recipe book).
- `index-*.css` (268.2 KiB) & `gameplay-*.css` (107.5 KiB) — hashed CSS Module layout rules for `Button`, `BaseSwitch`, `BaseSlider`, `BaseDropdown`, `DropdownItem`, `TabBar`, `BaseTextField`, `Modal`, `ScrollView`, `TitleBar`.
- `index-*.js` (2.46 MiB) — root scaling math (`Vc`) and the authoritative role color tables (`Cj = zl({id:"vanilla", ...})`, `Pj` Realms, `wj` Marketplace).

### Summary of Core Tokens (Full Machine-Readable Spec in [`docs/oreui-tokens.json`](oreui-tokens.json))

- **Unit & Scaling System** (from `Vc` in `index-*.js`):
  - `1rem = 5 * guiScale` physical pixels (`guiScale = 2` default → `1rem = 10px`; phone `guiScale = 3` → `1rem = 15px`).
  - **1 Ore UI pixel unit (`u`) = `0.2rem` = `guiScale` physical pixels** (rounded to integer px).
  - `--base1Scale = max(floor(guiScale / 2), 0.5)` px; `--minBorderWidth = max(--base1Scale, 1)` px.
- **Core Neutrals:** `#ffffff` (text), `#e6e8eb` (`neutral20`), `#d0d1d4` (`secondary` / `muted0`), `#b1b2b5` (`muted1` / `disabled` fill), `#8c8d90` (`neutral50` toggle/slider OFF track), `#58585a` (`neutral60` / disabled text & secondary shadow), `#48494a` (`neutral` button/header), `#313233` (`neutral80` panel / neutral ledge), `#242425` (`neutral90` deep well / text field), `#1e1e1f` (`neutral100` crisp border).
- **Semantic Accents:** Primary green `#3c8527` (hover `#2a641c`, pressed/ledge `#1d4d13`, bright caret `#6cc349`), Destructive red `#ca3636` (hover `#c02d2d`, pressed/ledge `#ad1d1d`), Informative blue `#2e6be5`, Notice `#d3791f` / `#ffe866`, Realms purple `#7345e5` (ledge `#4a1cac`).
- **Component Heights (in `rem`, ×`5*guiScale` for px):**
  - Button: `4.0rem` height (`2.0rem` padX, `0.4rem` bottom ledge, `0.4rem` press drop, `2.4rem` icon + `0.8rem` gap).
  - Toggle (`BaseSwitch`): `6.0rem × 2.8rem` track (`0.2rem` border, 50% `#3c8527` ON / 50% `#8c8d90` OFF), `3.2rem × 3.2rem` thumb (`#d0d1d4` face, `0.4rem` `#58585a` bottom bevel, `left: -0.2rem` OFF / `+2.6rem` ON).
  - Slider (`BaseSlider`): `3.2rem` container height, `1.2rem` track height (`0.2rem` border, `#3c8527` filled / `#8c8d90` unfilled, `0.2rem` step ticks), `3.2rem × 3.2rem` thumb (`0.4rem` bottom bevel).
  - Tab (`TabBar`): `4.8rem` default (`0.4rem` ledge), `4.4rem` active/pressed (`margin-top: 0.4rem`, ledge collapsed, `0.4rem` top accent strip), `-0.2rem` border overlap.
  - Dropdown item: `4.8rem` height, `1.6rem` padX, `0.2rem` border, `2.4rem` icon.
  - TextField (`BaseTextField`): `4.8rem` min-height, `1.6rem` font / `2.8rem` line-height, `0.6rem` top inset shadow (`#242425` or `#1e1e1f`) + `0.2rem` L/R/B border, `#6cc349` caret.
  - Header (`TitleBar`): `4.0rem`–`4.8rem` height, `0.4rem` padX, `4.0rem × 4.0rem` square icon buttons, `0.2rem` `#1e1e1f` divider.
  - Scrollbar: `0.8rem` width, `0.2rem` right inset, `0.4rem` top/bottom margin, `#aaaaaa` thumb.

### Exact Discrepancies Found in Current `src/skin.cpp` (`oreTexture()`)

Comparing [`src/skin.cpp`](../src/skin.cpp#L149-L156) against the real Ore UI tokens reveals why our current Ore UI mode looks slightly off:
- `Box::Button` currently uses face `#5A5B5C` / highlight `#7B7B7C` / shade `#48494A` — all shifted one step too bright! Real neutral button is face `#48494A` / top `#6D6D6E` / left `#7B7C7D` / bottom-inner `#5A5B5C` / 2-unit ledge `#313233`.
- `Box::ButtonOn` uses face `#639D52` / shade `#3C8527` (one step too pale!). Real primary green button is face `#3C8527` / top `#639D52` / left `#73A764` / bottom-inner `#50913D` / 2-unit ledge `#1D4D13`.
- `Box::Well` uses `#1B1B1C` instead of `#242425` (`neutral90`) with 2-unit `#1E1E1F` top inset shadow.
- `skin.cpp` bakes every distinct `(box, w, h, scale)` into a separate RGBA bitmap via `renderNineSlice()` + `pl::modmenu::registerImage()` (capped at `kMaxBoxImages = 256`), has no pressed-state ledge collapse, and only renders ASCII 8×8 from `Mojangles.ttf` without `Minecraft-Ten` headings or `NotoSans` Unicode fallback.

---

## 3. Runtime Game Asset Loading & Calling the Game's Font/Text Renderer

### 3.1 Loading Game Fonts & Assets at Runtime (Zero Shipped Mojang Files)

BE-Matica's `ZipArchive` + `gameArchiveCandidates()` ([`src/zipfile.cpp`](../src/zipfile.cpp#L156-L186)) already discovers all installed Minecraft split APKs (`base.apk`, `split_config.arm64_v8a.apk`, `split_install_pack.apk`) from `/proc/self/maps` and sibling directory scans — **no Android `AAssetManager` JNI plumbing or game hooks needed**.

Verified font entries inside `split_install_pack.apk` and their compatibility with BE-Matica's already-linked `plutovg` (`plutovg-stb-truetype.h` line 1299 explicitly supports both TrueType `\x00\x01\x00\x00` and OpenType CFF `OTTO`):

| Role | APK Path Pattern | Format | Size | Runtime Strategy |
|---|---|---|---:|---|
| UI text (Ore UI primary) | `assets/assets/gui/dist/hbui/fonts/Minecraft-Seven-Pixel-Perfect-*.otf` (or `Minecraft-Seven-*.otf`) | OpenType CFF (`OTTO`) | 52 KiB / 31 KiB | Match prefix + `.otf` (avoid content hash); fallback to `assets/assets/fonts/Mojangles.ttf` (72 KiB TrueType, unhashed) |
| Headings | `assets/assets/resource_packs/vanilla/font/minecraft-ten.ttf` (unhashed!) or `.../hbui/fonts/Minecraft-Ten-*.otf` | TrueType `glyf` / CFF | 127 KiB / 20 KiB | Prefer unhashed `vanilla/font/minecraft-ten.ttf` |
| Subheadings | `assets/assets/gui/dist/hbui/fonts/MinecraftFiveV3-*.ttf` (or `Minecraft-Five-*.otf`) | TrueType `glyf` / CFF | 55 KiB / 20 KiB | Match prefix |
| Unicode / Body fallback | `assets/assets/gui/dist/hbui/fonts/NotoSansMerged-Regular-*.ttf` | TrueType `glyf` | 5.4 MiB | Lazy-load only when a non-ASCII codepoint misses the Minecraft font (avoids 5.4 MiB RAM unless needed!) |
| Optional Ore UI icons | `assets/assets/gui/dist/hbui/assets/{Checkmark,Chevron-*,Close,Settings}-*.png` | PNG | ~0.3–1 KiB each | Optional; BE-Matica's procedural/SVG `src/icons.cpp` already avoids shipping or depending on hashed icon names |

### 3.2 Calling the Game's Native Font/Text Renderer (`MinecraftUIRenderContext` & `Font`)

**Yes — it is technically possible** from an in-game UI render hook, using the exact same `UI/Fill`, `UI/Sprite`, and `UI/Text` (`UIText.material.bin`: `Bitmap`, `BitmapSmooth`, `TrueType`, `MSDF` via `msdfgen` at `0x7034ca4`+) pipeline that JSON UI and the HUD use.

Verified 1.26.70.3 ELF addresses and ABI details:

- **Hook point (HUD / JSON UI pass):**
  - `UIScene::render(ScreenContext&, const FrameRenderObject&)` at **`0x9253988`** (`UIScene.cpp`). It stack-constructs a `MinecraftUIRenderContext` (`auStack_188`, ≤320 B) via **`0xacc7c40`**(`this`, `IClientInstance*`, `ScreenContext*`, `const UIScene*`), calls `VisualTreeUI::render` (**`0x9240dcc`**), and destroys it via **`0xacc8154`**.
  - Hooking `VisualTreeUI::render` (`0x9240dcc(VisualTreeUI*, MinecraftUIRenderContext*)`) — or calling after `0x9240dcc` inside a hook on `UIScene::render` (`0x9253988`) — gives a ready, initialized `MinecraftUIRenderContext* ctx` on the active UI render thread.
- **`MinecraftUIRenderContext` layout & vtable (`0x13be4468`):**
  - `ctx + 0x08`: `IClientInstance*`
  - `ctx + 0x10`: `ScreenContext*` (`*(ScreenContext + 0xb0)` = `Tessellator*`, already verified in `src/game.hpp`!)
  - `ctx + 0x38`: `float mTextAlpha` (default `1.0f`)
  - `ctx + 0xd0`: `FontHandle` (fetched from `ClientInstance` vtable `+0x218` in ctor). Calling **`FontHandle::getFont()` (`0x8cd8f68`)** on `ctx + 0xd0` returns the active `Font*` (honoring player resource packs!).
  - Verified vtable slots on `0x13be4468`:
    - `+0x10` `[2]` `0xacc8454`: `float getLineLength(Font&, const std::string&, float fontSize, bool showColorSymbol)` → calls `Font` vtable `+0x38` (`0x8ccd12c`).
    - `+0x18` `[3]` `0xacc847c` / `+0x20` `[4]` `0xacc8484`: `getTextAlpha()` / `setTextAlpha(float)`.
    - `+0x28` `[5]` `0xacc848c`: `void drawDebugText(const RectangleArea&, const std::string&, const mce::Color&, float alpha, ui::TextAlignment, const TextMeasureData&, const CaretMeasureData&)` (auto-resolves `Font*` from `ctx + 0xd0`!).
    - `+0x30` `[6]` `0xacc85d8`: `void drawText(Font&, const RectangleArea&, const std::string&, const mce::Color&, float alpha, ui::TextAlignment, const TextMeasureData&, const CaretMeasureData&)`.
    - `+0x38` `[7]` `0xacc86d4`: `void drawText(Font&, const RectangleArea&, std::string_view, ...)` overload.
    - `+0x40` `[8]` `0xacc89a0`: `void flushText(float deltaTime, std::optional<float> maxAlpha)` — flushes queued text batches through `Font` + `UI/Text` (`0x11896100`).
    - `+0x48` `[9]` `0xacc9854` / `+0x50` `[10]` `0xacc9c10` / `+0x58` `[11]` `0xacca198`: `drawImage` / `drawNineslice` / `flushImages`.
    - `+0x80` `[16]` `0xaccbe9c`: `void drawRectangle(const RectangleArea&, const mce::Color&, float alpha, int thickness)` → calls `ScreenRenderer::drawRect` (`0x8ca6768`).
    - `+0x88` `[17]` `0xaccbf48`: `void fillRectangle(const RectangleArea&, const mce::Color&, float alpha)` → calls `ScreenRenderer::fill` (`0x8ca61e8`, which uses `Tessellator` + `BE_RenderMeshImmediately` with `UI/Fill`!).
    - `+0x90..+0xa8` `[18..21]` (`0xaccbfd0`, `0xaccc004`, `0xaccc038`, `0xaccc060`): stencil ref & `fillRectangleStencil`.
    - `+0xb0` `[22]` `0xaccc090` / `+0xb8` `[23]` `0xaccc230`: `enableScissorTest(const RectangleArea&)` / `disableScissorTest()`.
    - `+0x108` `[33]` `0xacca5ec`: `mce::TexturePtr getTexture(const ResourceLocation&, bool forceReload)`.
- **`Font` hierarchy (4 concrete vtables sharing base methods):**
  - Vtables at `0x13a582e0` (38 slots), `0x13a59478` (37 slots), `0x13a599e0` (38 slots), `0x13a5c500` (38 slots) — covering `BitmapFont`, `SmoothFont`, `TrueTypeFont` (`TrueTypeFont.cpp` near `0x8cc0e8c`), and `MsdfFont`.
  - Shared slots across all 4: `+0x28` (`0x8cd05ec`, core draw-text segment), `+0x38` (`0x8ccd12c`, `getLineLength`), `+0x90`/`+0x98` (`0x8cd2274`/`0x8cd22ac`, cache clear).

### 3.3 Recommendation: Overlay + Runtime APK Fonts First, Native Hook Optional

| Criterion | Path A: `pl::modmenu` Overlay + Runtime APK Fonts (Recommended Default) | Path B: `UIScene::render` + `MinecraftUIRenderContext` Hook |
|---|---|---|
| Survives Minecraft updates | **Yes** (0 game signatures/offsets needed for UI) | **No** (vtable slots + `TextMeasureData`/`RectangleArea` ABI must be re-verified every update) |
| Works over Ore UI screens | **Yes** (launcher overlay renders above both JSON UI and Ore UI) | **Partial** (`UIScene::render` only runs on JSON UI scenes like `hud_screen`; pure Ore UI menus use `OreUI::Scene::render` `0x8c5475c` which has no `MinecraftUIRenderContext`) |
| Desktop preview (`panel_preview.cpp`) | **Yes** (already runs offline on Linux with zero phone needed) | **No** (requires live game + RenderDragon) |
| Font fidelity | **Pixel-identical** (`plutovg` loads the player's actual `Minecraft-Seven-*.otf`, `minecraft-ten.ttf`, `Mojangles.ttf`, and `NotoSansMerged-*.ttf` from APK) | **Identical** + auto-honors custom font resource packs via `FontHandle` + GPU MSDF |
| Input handling | Already wired (`pl::input::registerTouchCallback`) | Needs coordinate conversion between touch px and GUI-scaled `UIScene` space |

**Verdict:** Build the native Ore UI kit on **Path A** (retained `pl::modmenu::DrawCommand` list using pure `RectFilled` bevel strips + runtime-loaded APK fonts via `plutovg`), keeping the draw backend behind a 4-method `OreCanvas` interface (`fillRect`, `drawImage`, `drawText`, `pushClip/popClip`) so **Path B** (`MinecraftUIRenderContext`) or a **Path C** batched GLES3 2D pass can be plugged in later without rewriting a single widget.

---

## 4. Performance: Gameface/Renoir vs. Native C++ Quads

Direct measurements from `split_install_pack.apk` and `libminecraftpe.so` (1.26.70.3) confirm native C++ quads are **orders of magnitude cheaper** than Gameface HTML/CSS:

| Dimension | Gameface / Ore UI (HTML + CSS + JS) | Native C++ Ore UI Kit (BE-Matica) |
|---|---|---|
| **Runtime stack** | Embedded V8 JS engine + Coherent DOM + CSS cascade + Flexbox + React/Solid reconciliation + Renoir frontend/backend + `Gameface Resource Thread` | Single C++ layout pass on state/touch change; **0 CPU work on idle frames** (retained `DrawCommand` list) |
| **Bundle / memory footprint** | **4.04 MiB** minified JS (`index` 2.46 MiB + `gameplay` 1.58 MiB) + **678.3 KiB** CSS (3,714+ custom properties) + V8 heap + DOM tree + Renoir scratch RTs + 128-vec4 CB rings | ~15–25 KiB compiled C++ + ~150 KiB loaded font bytes (`Minecraft-Seven` + `minecraft-ten`) + small glyph cache |
| **Fragment shader cost** (compiled ESSL 310 in `.material.bin`) | `Gameface/Standard`: **509 lines, 38 `if` branches, 7 `texture()` taps**; `Gameface/StandardRare`: **1,066 lines, 84 `if` branches, 15 `texture()` taps**; `Gameface/Renoir`: **146 lines, 11 branches, 3 taps** | `UI/Fill` equivalent: **11 lines, 0 branches, 0 texture taps** (`UI/Text`: 20 lines, 0 branches, 1 tap; `glquads.cpp` frag: 12 lines, 1 branch, 1 tap) |
| **GPU passes & state** | Multiple offscreen RTs (`RenoirScratchLayerTexture`), stencil clip passes (`Gameface/Stencil`), 9 shader pipelines, `0x1a0`-byte per-batch command marshaling into `BgfxFrameBuilder` | Single overlay pass, **0 offscreen RTs**, **0 stencil passes**, **~60–180 total quads** for the entire BE-Matica panel |
| **Draw count per elevated button** | 9-slice textured mesh (9 quads = 18 tris) + 509-line uber-shader + UBO update + text quad(s) | **6 `RectFilled` calls** (outer border, face, top specular, left specular, bottom/right inner bevel, 2-unit bottom ledge) + label glyphs — **0 texture registrations** |

**Important optimization to include in our native kit:** Today `src/skin.cpp` calls `renderNineSlice()` + `pl::modmenu::registerImage()` for every distinct `(box, w, h, scale)` (allocating up to 256 GPU textures) AND calls `registerImage()` per `(glyph, scale, color, shadow)` tuple. Switching Ore UI boxes to pure `RectFilled` strips **eliminates 100% of box texture uploads**, and pre-packing a small alpha-tinted or per-size glyph strip cache keeps text texture count bounded and fast.

---

## 5. Concrete Implementation Plan: Native "Ore UI Kit"

### 5.1 Architecture & Files (No Changes to `src/oreui.cpp` DDUI Forms)

Keep `src/oreui.cpp` untouched (it handles Bedrock DDUI server-style forms). Upgrade BE-Matica's drawn panel (`Style::OreUi`) with a clean, token-driven kit:

1. **`src/oreui_tokens.hpp`** — `constexpr` C++ structs mirroring `docs/oreui-tokens.json` (can be checked against JSON in `tests/`): `Palette`, `RoleColors`, `BevelSpec`, `Metrics` (`u(guiScale)`, `rem(r, guiScale)`).
2. **`src/oreui_kit.hpp` / `src/oreui_kit.cpp`** — stateless immediate-mode widget primitives emitting into a backend-agnostic `OreCanvas` (default implementation pushes into `std::vector<pl::modmenu::DrawCommand>` + records hit rects in `controls_`).
3. **`src/skin.cpp` update** — load `Minecraft-Seven-Pixel-Perfect-*.otf` (fallback `Minecraft-Seven-*.otf` → `Mojangles.ttf`) for UI labels, `minecraft-ten.ttf` (fallback `Minecraft-Ten-*.otf`) for headings, and lazily load `NotoSansMerged-Regular-*.ttf` only if a string contains codepoints absent from the Minecraft font. Rasterize via `plutovg` at exact integer `guiScale` sizes (hard alpha threshold for pixel-perfect mode, smooth AA for `NotoSans`).
4. **`src/materials_panel.cpp` update** — when `skin::oreUi()` is active, render through `oreui_kit` primitives (tracking `pressedControl_` on `ACTION_DOWN` / `ACTION_MOVE` / `ACTION_UP` so buttons & tabs physically depress by `2u = 0.4rem` while held!).

### 5.2 Exact Draw Recipes for All 10 Primitives

Let `u = std::max(1, guiScale)` (1 Ore UI pixel unit = `0.2rem`; compute `guiScale = std::clamp<int>(std::lround(sh / 360.0f), 1, 4)` or derive from `font / 8.0f`, snapped to integer pixels so every border is razor-sharp):

1. **`panel(x, y, w, h, elevated)`**:
   - Optional `1u` cast shadow strip at bottom/right (`rgba(0,0,0,0.25)`).
   - `1u` solid `#1e1e1f` outer border rect.
   - Inner fill `#313233` (`neutral80`), or for elevated panels (`#48494a` face + `1u` `#5a5b5c` top/side specular + `2u` `#313233` bottom ledge).
   - Well variant (`well(x, y, w, h)`): `1u` `#1e1e1f` border, `2u` `#1e1e1f` top inset shadow, `#242425` (`neutral90`) fill.
2. **`header(x, y, w, h, title, actions)`**:
   - Height `20u` (`4.0rem`, or `24u` `4.8rem` tall). Fill `#48494a`, `1u` top specular `#6d6d6e`, `1u` `#1e1e1f` bottom divider, `1u` `rgba(0,0,0,0.25)` drop shadow directly below divider.
   - Title in `Minecraft Ten` (or `Minecraft Seven` at `8u` = `1.6rem`), `#ffffff`, no drop shadow; square `20u × 20u` icon buttons at right with `2u` (`0.4rem`) outer padding.
3. **`button(x, y, w, h, label, icon, variant, state)`**:
   - `variant ∈ {Primary, Secondary, Neutral, Destructive}`, `state ∈ {Default, Hovered, Pressed, Disabled, Focused}`.
   - Default/Hovered (elevated, height `20u` = `4.0rem`):
     1. If `Focused`: `1u` `#ffffff` outer ring (`x-u, y-u, w+2u, h+2u`).
     2. Outer border: `1u` `border` (`#1e1e1f`, disabled `#58585a`).
     3. Bottom 3D ledge: `2u` tall strip above bottom border in `ledge` (`#1d4d13` / `#58585a` / `#313233` / `#ad1d1d`).
     4. Main face rect (`y+u` to `y+h-3u`) in `face` (`#3c8527` / `#d0d1d4` / `#48494a` / `#ca3636`).
     5. Inner `1u` specular strips around face: top (`top`), left (`left`), bottom-inner & right (`bottomInner`).
     6. Centered label (`Minecraft Seven`, `8u` = `1.6rem`, `text` color, `0` shadow) vertically centered on the **face** (shifted up `1u` relative to total height because of the `2u` ledge).
   - Pressed: shift entire rect down by `2u` (`y += 2u, h -= 2u`), omit the `2u` bottom ledge, use `pressed` strip colors (`#1d4d13` / `#b1b2b5` / `#313233` / `#ad1d1d`), center label in the compressed face.
4. **`toggle(x, y, on, disabled, focused)`**:
   - Track `30u × 14u` (`6.0rem × 2.8rem`): `1u` `#1e1e1f` border; left half `#3c8527` (with centered `1u × 6u` white `|` indicator), right half `#8c8d90` (with centered `6u × 6u` `1u`-stroke hollow square `O` indicator).
   - Thumb `16u × 16u` (`3.2rem × 3.2rem`), positioned at `x - u` (OFF) or `x + 13u` (ON), `y - u`: drawn using `Secondary` elevated button recipe (`#1e1e1f` border, `#d0d1d4` face, `#e3e3e5` specular, `2u` `#58585a` bottom bevel).
5. **`slider(x, y, w, value01, steps, dragging, disabled)`**:
   - Container height `16u` (`3.2rem`). Track centered vertically, height `6u` (`1.2rem`), `1u` `#1e1e1f` border: filled left segment `#3c8527`, unfilled right segment `#8c8d90`. Optional `1u` (`0.2rem`) `#1e1e1f` vertical step ticks if `steps > 0`.
   - Thumb `16u × 16u` (`3.2rem × 3.2rem`) centered on `x + value01 * w`, drawn with `Secondary` elevated button recipe (`2u` `#58585a` bottom bevel).
6. **`tabs(x, y, w, labels[], activeIdx, pressedIdx)`**:
   - Row of equal-width tabs sharing `-1u` (`-0.2rem`) horizontal border overlap.
   - Inactive tab: height `24u` (`4.8rem`), `Neutral` elevated recipe (`2u` `#313233` bottom ledge).
   - Active/selected tab: height `22u` (`4.4rem`), `y += 2u` (`margin-top: 0.4rem`), ledge collapsed (`#313233` face, `#5a5b5c` top, `#464747` bottom), plus `2u` (`0.4rem`) top highlight strip (`#ffffff` or `#3c8527`) flush inside the top border.
7. **`dropdown(x, y, w, selectedLabel, options[], open, hoveredIdx)`**:
   - Closed trigger: `button(..., Neutral/Secondary, Elevated)` with right-aligned chevron (`ChevronDown` / `ChevronUp`).
   - Open menu (drawn in deferred overlay pass on top of siblings, equivalent to `z-index: 9999`): `1u` `#1e1e1f` border, `2u` top padding, stacked `24u` (`4.8rem`) rows in `neutral60` (`#58585a` default, `#48494a` hovered, `#313233` selected) with `8u` (`1.6rem`) padX, `Minecraft Seven` `8u` label, and left checkmark/icon (`12u × 12u`).
8. **`scroll(x, y, w, h, contentH, scrollY)`**:
   - Clip viewport cleanly (software row culling as today, plus `enableScissorTest` if rendered via Path B/GLES3).
   - When `contentH > h`: track `4u` (`0.8rem`) wide, inset `1u` (`0.2rem`) from right edge and `2u` (`0.4rem`) top/bottom; thumb height `max(12u, trackH * trackH / contentH)`, solid `#aaaaaa`, sharp 90° corners.
9. **`text(x, y, text, style, color)`**:
   - Styles: `Heading` (`Minecraft Ten`, `10u`–`12u`), `SubHeading` (`Minecraft Five`, `8u`), `Ui` (`Minecraft Seven`, `8u` = `1.6rem`, line-height `10u` = `2.0rem`), `Body` (`Noto Sans` / `Minecraft Seven`, `7u`–`8u`), `Muted` (`#d0d1d4` dimmer / `#b1b2b5` dimmest), `Disabled` (`#58585a`). **Never draw drop shadow in Ore UI mode.**
10. **`textField` & `focusRing`**:
    - `textField`: `24u` (`4.8rem`) min-height, `well` inset (`3u` top shadow + `1u` L/R/B `#1e1e1f`), `#ffffff` text, `#b1b2b5` placeholder, `1u`-wide `#6cc349` blinking caret.
    - `focusRing`: `1u` `#ffffff` outer frame around any focused control (`#000000` on light `secondary`/`neutral20` surfaces).

### 5.3 Pixel-Parity Verification Workflow

To guarantee genuine pixel parity with real Ore UI (not eyeballed guesses):
1. **Desktop Kit Showcase (`tools/panel_preview.cpp` + `scripts/preview.sh`):**
   - Point `PREVIEW_APK` at the real `split_install_pack.apk` so `panel_preview` loads the exact `Minecraft-Seven-Pixel-Perfect-*.otf` and `minecraft-ten.ttf` fonts (never the Java `ascii.png` stand-in).
   - Add an `ore_kit` render mode to `panel_preview` outputting `build/preview/ore_kit_2x.png` (`guiScale=2`) and `ore_kit_3x.png` (`guiScale=3`) showing every primitive side-by-side in all states (default, hovered, pressed, focused, disabled).
2. **Real In-Game Reference Capture:**
   - Capture an uncompressed real Ore UI Settings / Create New World screen on the test device at matching resolution & GUI scale: `adb exec-out screencap -p > reference_oreui.png`.
3. **Automated Side-by-Side & Pixel-Strip Diff:**
   - Write a small host Python verification script (`scripts/verify_oreui_parity.py`) that:
     1. Crops matched controls (primary button, neutral button, secondary button, toggle ON/OFF, slider, tab active/inactive, text field, panel well, scrollbar) from `reference_oreui.png` and `ore_kit_3x.png` into a single side-by-side comparison PNG (visual inspection).
     2. Asserts exact RGB equality (ΔE = 0 / ±1 LSB) on sampled vertical & horizontal color strips (outer border, specular top/left/bottom, fill, 2-unit ledge, text color) and verifies border/ledge pixel thickness equals `1u` / `2u` at the target `guiScale`.
     3. Fails if any scaled-image warning (`gScaledImages > 0`) or launcher-font fallback (`gLauncherText > 0`) occurs in `panel_preview`.
