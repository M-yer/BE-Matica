# Runtime Ore UI (`hbui`) Injection Research (Minecraft Bedrock 1.26.70.3)

**Goal:** Determine how Minecraft Bedrock's Coherent Gameface engine loads `assets/assets/gui/dist/hbui/*` at runtime, identify the single cleanest native hook point to inject mod-owned JS/CSS/assets **without shipping any Mojang files**, verify how injected JS can talk to native C++ and register screens/routes, design a concrete minimal PoC for (a) a BE-Matica button in Pause/Settings and (b) a "BE-Matica News" Inbox category (compared against `research/inbox`), and evaluate version fragility and crash safety.

**Clean-room scope & inspected artifacts:**
- **Binary:** Official Minecraft Bedrock Android arm64 `1.26.70.3` `libminecraftpe.so` (plus `1.26.52.3` and `1.26.60.4` `libminecraftpe.so` solely for cross-version exported symbol verification). All addresses below are **unbased ELF virtual addresses** (Ghidra `FUN_` names equal ELF vaddr `+ 0x100000`).
- **APK copies found on disk:**
  - `1.26.70.3` split APKs: `/run/media/mayer/Primary/Mayer Factory/Mayer Projects/Personal Projects/levi-litematica/re/mcpe-1.26.70.3/{base.apk, arm64.apk}` — note these two splits contain code/manifest/DEX/`.so`, **not** `assets/assets/gui/dist/hbui/`. (Same for `mcpe-1.26.66.1/{base.apk, arm64.apk}`.)
  - Asset split pack (`1.26.60.4`): `/run/media/mayer/Primary/DevTools/downloads/mcpe-apk/split_install_pack.apk` (942 MiB, with full file index at `.../mcpe-apk/list.txt`) — contains `assets/assets/gui/dist/hbui/`.
- **Public Coherent Gameface C++ SDK interfaces** (`IAsyncResourceHandler`, `IAsyncResourceRequest`, `IAsyncResourceResponse`, `IEventHandler`, `View`, `Binder`). No third-party mods inspected.

---

## Executive Summary

1. **Zero-signature hook surface (21/21 exported `.dynsym` symbols):** Mojang builds Coherent Gameface (`cohtml::*`) with default visibility inside `libminecraftpe.so`. Every core Gameface resource and JS-binding symbol (`ResourceLoader`, `ResourceRequestJob`, `ViewImpl`, `Detail::ViewBinder`, `IEventHandler::operator new`) is exported in `.dynsym` with **21/21 identical mangled names across `1.26.52.3`, `1.26.60.4`, and `1.26.70.3`** — resolvable via plain `dlsym()` with **zero pattern scanning and zero struct offsets**.
2. **Single best resource hook:** Hook exported `cohtml::ResourceLoader::ResourceLoader` (`0x6009b84`) to wrap Mojang's `cohtml::IAsyncResourceHandler*` with a thin proxy. Minecraft serves Ore UI under the **`ui://`** scheme (not `coui://`). Our proxy:
   - **Short-circuits** requests for virtual mod assets (`ui://hbui/bematica.js`, `ui://hbui/bematica.css`, `ui://hbui/bematica/img/*`) directly from memory/cache.
   - **Wraps `IAsyncResourceResponse*`** only for unhashed `ui://hbui/index.html` (593 B) to insert `<script src="/hbui/bematica.js"></script>` before `<script defer="defer" src="/hbui/index-*.js">` and `<link href="/hbui/bematica.css" rel="stylesheet">` before `</head>`.
   - **Passes through** all other URLs with zero overhead and zero modification to any hashed `.js` or `.css` bundle.
3. **Zero-bundle-patch UI integration:** Mojang injects embedded `cohtml.js` (`0x252ea80`) via `ViewImpl::AddInitialScript` (`0x62b649c`) before loading `index.html`, so `window.engine` already exists when `<script src="/hbui/bematica.js">` executes — **before** `index-<hash>.js` runs. Both **Inbox** (`/inbox`, via `facet:updated:vanilla.inbox`) and **Ore UI Settings** (`/oreui-settings`, via `query:subscribe/vanilla.menus.settings*` + `window.__commands__`) are 100% data-driven, so our preload script injects a "BE-Matica" Settings button and a "BE-Matica News" Inbox category purely by intercepting `window.engine` and `window.__commands__` — **without touching a single minified symbol or webpack hash in `index-*.js`**.
4. **Important Pause Screen caveat:** In `1.26.70.3`, the in-game **Pause screen** (`/__bedrock__/pause_screen`, `0x21fa3d3`) is still legacy Bedrock **JSON UI**, not Ore UI. Adding a button via HBUI targets **Ore UI Settings (`/oreui-settings`)** (opened from Pause → Settings or Main Menu → Settings) and/or **Main Menu (`/main-menu`)**, while Pause itself remains JSON UI (or BE-Matica's existing overlay button).

---

## 0. Inventory of `assets/assets/gui/dist/hbui/` Files

From `/run/media/mayer/Primary/DevTools/downloads/mcpe-apk/split_install_pack.apk` (`1.26.60.4`), `hbui/` contains 1,275 files total (1,189 PNG, 17 JPG, 16 GIF, 11 OTF, 9 TTF, 8 JPEG, 6 CSS, 5 TXT, 4 JSON, 4 JS, 4 HTML, 3 WebM, 1 SVG).

### HTML Entrypoints, Bundles, Themes & Routers

| File (under `assets/assets/gui/dist/hbui/`) | Size | Hashed? | Role |
|---|---:|---|---|
| **`index.html`** | **593 B** | **No** | Main Ore UI shell (116 menu routes: Main Menu, Play, Inbox, Settings, Profile, Achievements, Realms, Marketplace) |
| `index-018f0e6740b840233f22.js` | 2,463,518 B | Yes (20-hex) | **Single monolithic menu bundle** — all 116 routes including Inbox (`/inbox/:tab?`, `/message/:messageId/:instanceId?`), Ore UI Settings (`/oreui-settings/:tab?`), and Main Menu (`/main-menu`). **There are no separate per-screen lazy JS chunks.** |
| `index-aa96eedc6c94fe36a35b.css` | 268,228 B | Yes | Hashed CSS Modules for menu components |
| `menus-theme-ed1e9065b019d5f4427f.css` | 63,636 B | Yes | 965+ Ore UI CSS custom properties (`.menus`, `.realms`, `.neutral90`) |
| **`gameplay.html`** | **599 B** | **No** | In-game Ore UI shell (5 routes: `/gameplay/death`, `/gameplay/bedtime`, `/gameplay/data-driven`, `/gameplay/trade`, `/gameplay/pause-menu/debug-drawer`) |
| `gameplay-6de8e340eddced55490b.js` | 788,829 B | Yes | Monolithic gameplay bundle |
| `gameplay-2778064b6874c712adbb.css` | 107,521 B | Yes | Gameplay CSS Modules |
| `gameplay-theme-922e7c15cd35326d4a6a.css` | 141,445 B | Yes | 2,656 gameplay theme CSS custom properties |
| `gameplay-react.html` / `gameplay-solid.html` | 611 B each | No | Alternate experimental container UI shells (`gameplay-react-*.{js,css}`, `gameplay-solid-*.{js,css}`) |
| **`routes.json`** | **10,649 B** | **No** | Native C++ route table mapping 116 menu routes → `/hbui/index.html`, 5 gameplay routes → `/hbui/gameplay.html`, plus editor routes |
| `routes-react.json` / `routes-solid.json` | 354 / 290 B | No | Experimental container route tables |
| `atlas.json` | 39,622 B | No | Sprite atlas manifest (`menus-atlas-*.png`, `gameplay-atlas-*.png`) |

**Exact contents of `index.html` (593 bytes):**
```html
<!doctype html><html><head><meta http-equiv="Content-type" content="text/html; charset=utf-8"/><meta name="viewport" content="width=device-width,initial-scale=1,shrink-to-fit=no,viewport-fit=cover"/><meta name="apple-mobile-web-app-capable" content="yes"/><script defer="defer" src="/hbui/index-018f0e6740b840233f22.js"></script><link href="/hbui/index-aa96eedc6c94fe36a35b.css" rel="stylesheet"><link href="/hbui/menus-theme-ed1e9065b019d5f4427f.css" rel="stylesheet"><link href="/hbui/gameplay-theme-922e7c15cd35326d4a6a.css" rel="stylesheet"></head><body><div id="root"></div></body></html>
```

**Key structural takeaway:** Because `index.html` is **unhashed** and loads the entire Ore UI menu app via a single `<script defer="defer" src="/hbui/index-<hash>.js">`, injecting a non-deferred `<script src="/hbui/bematica.js"></script>` into `index.html` executes deterministically before the entire menu app — without ever needing to know or patch any hashed `.js` or `.css` filename.

---

## 1. How Gameface Loads `hbui` Resources & Single Best Hook Point

### 1.1 Three-Layer Loading Pipeline (1.26.70.3 ELF Addresses)

```
OreUI::LibraryImpl::createView (0x92fb728)
  ├─ 0x937985c: normalizes "/hbui/index.html" → "ui://hbui/index.html"
  ├─ view->AddInitialScript("window.__bedrockProvidedCohtmljs = true;")  [vtable +0x200, 0x62b649c]
  ├─ view->AddInitialScript(kEmbeddedCohtmlJs @ 0x252ea60)               [vtable +0x200, 0x62b649c]
  └─ view->LoadURL("ui://hbui/index.html")                               [vtable +0x18,  0x62a79fc]
        │
        ▼
[Layer 1: Coherent Gameface — ALL symbols exported in .dynsym]
  cohtml::SystemImpl::SystemImpl (0x61901fc, call @ 0x61902a0)
    └─ cohtml::ResourceLoader::ResourceLoader(this, IAsyncResourceHandler*, bool, SystemImpl*)  [0x6009b84]
         stores handler at this + 0x18
  cohtml::ResourceLoader::LoadResourceAsync(IntrusivePtr<ResourceRequestJob>&)                  [0x600a598]
    └─ tail-calls mResourceHandler->OnResourceRequest(job + 0x10, job + 0x00)                   [vtable +0x10]
         x0 = cohtml::IAsyncResourceHandler*
         x1 = cohtml::IAsyncResourceRequest*  (job + 0x10 = cohtml::AsyncResourceRequest)
         x2 = cohtml::IAsyncResourceResponse* (job + 0x00 = cohtml::ResourceRequestJob)
        │
        ▼
[Layer 2: Mojang OreUI Scheme Dispatcher & Async Pack Reader — unexported]
  OreUI::CompositeResourceHandler (ctor 0xb383a74; primary vtable 0x13c270c8; IAsyncResourceHandler vtable 0x13c27130)
    └─ OnResourceRequest (thunk 0xb380924 → 0xb380740):
         1. Calls url = req->GetAbsoluteURL() [vtable +0x20, 0x60121f8] (e.g. "ui://hbui/index.html")
         2. Prefix-matches scheme vector (+0x10..+0x18, stride 0x20):
              "ui://", "pack://", "id://", "qr://", "structure://", "profile-img://",
              "http://", "https://", "geo-item://", "paperdoll://", "minimap://"
              (Note: coui:// is NOT used by Mojang; only Gameface's internal mock CSS references it.)
         3. Dispatches "ui://" to OreUI::RegisteredResourceHandler (OreUIRegisteredResourceHandler.cpp, 0x203a87c)
              → _requestPackResource (0x93920a0) queues work on "Gameface Resource Thread" (0x1edec09)
              → 0x937d814 → shared reader 0x937cd38 → allocates buffer via lambda 0x9396d14 → 0xb3817dc
                → response->GetSpace(size) [vtable +0x10, 0x60127c4]
         4. Finishes with response->Finish(status) [vtable +0x48, 0x601310c] (0 = Success, 1 = Failure)
        │
        ▼
[Layer 3: Core::FileSystem → Android AssetManager]
  Shared reader 0x937cd38 opens files through Core::FileSystem virtual interface (open +0x10, seek +0x20,
  tell +0x28, read +0x10), backed on Android APK assets by imported libandroid.so AAssetManager_open / AAsset_read.
```

> **Important separate path for `hbui/routes.json`:** `hbui/routes.json` (`0x210957a`), `hbui/routes-react.json` (`0x25326d8`), and `hbui/routes-solid.json` (`0x25326ef`) are **NOT** loaded through Gameface's `ResourceLoader`. They are read directly by C++ `OreUI::Router` (`0x935c6dc` → `0x9352244` → `0x937cd38`) via `Core::FileSystem` and parsed into native C++ route structs (`0x9366d8c` / `0x935282c`).

### 1.2 Verified Vtable Layouts of Coherent's Resource Interfaces (`1.26.70.3`)

Verified from ELF `.rela.dyn` entries for `_ZTVN6cohtml21IAsyncResourceHandlerE` (`0x13883d38`), `_ZTVN6cohtml20AsyncResourceRequestE` (`0x13883810`), and `_ZTVN6cohtml18ResourceRequestJobE` (`0x13883898`). (`vptr` points to vtable base `+ 0x10`.)

**`cohtml::IAsyncResourceHandler` (3 pure virtuals):**
| `vptr` offset | Slot | Method |
|---:|---:|---|
| `+0x00` / `+0x08` | 0 / 1 | `~IAsyncResourceHandler()` (D2 / D0) |
| `+0x10` | 2 | `void OnResourceRequest(const IAsyncResourceRequest*, IAsyncResourceResponse*)` |
| `+0x18` | 3 | `void OnResourceStreamRequest(const IAsyncResourceRequest*, IAsyncResourceStreamResponse*)` |
| `+0x20` | 4 | `void OnAbortResourceRequest(unsigned int id)` |

**`cohtml::IAsyncResourceRequest` (`AsyncResourceRequest`, 13 virtuals):**
| `vptr` offset | Slot | Method | ELF vaddr |
|---:|---:|---|---:|
| `+0x10` | 2 | `unsigned GetId() const` | `0x6011d70` |
| `+0x18` | 3 | `const char* GetURL() const` | `0x60121d4` |
| **`+0x20`** | **4** | **`const char* GetAbsoluteURL() const`** *(used by Mojang's dispatcher)* | **`0x60121f8`** |
| `+0x28`..`+0x70` | 5..14 | `GetMethod`, `GetUsername`, `GetPassword`, `GetHeaderValue`, `GetHeadersCount`, `GetHeaderName`, `GetHeaderValue(idx)`, `GetBody`, `GetBodySize`, `GetFallbackURLs` | `0x601221c`..`0x6011d78` |

**`cohtml::IAsyncResourceResponse` (`ResourceRequestJob`, 8 virtuals):**
| `vptr` offset | Slot | Method | ELF vaddr |
|---:|---:|---|---:|
| **`+0x10`** | **2** | **`void* GetSpace(unsigned long long size)`** | **`0x60127c4`** |
| `+0x18` | 3 | `void ReceiveUserImage(const UserImageData&)` | `0x60129d4` |
| `+0x20` | 4 | `void ReceiveOptimizedData(const DataBuffer*)` | `0x6012b70` |
| `+0x28` | 5 | `void SignalProgress()` | `0x6012c74` |
| **`+0x30`** | **6** | **`void SetStatus(unsigned short code)`** | **`0x6012d5c`** |
| `+0x38` | 7 | `void SetResponseURL(const char* url)` | `0x6012d6c` |
| **`+0x40`** | **8** | **`void SetHeader(const char* name, const char* value)`** | **`0x6012d78`** |
| **`+0x48`** | **9** | **`void Finish(Status status)`** (`0 = Success`, `1 = Failure`) | **`0x601310c`** |

*(Note: `ResourceRequestJob::GetSpace` (`0x60127c4`) also supports reallocation: when `*(int*)(job + 0x150) == 0` (`NullTerminate::Yes`), it automatically allocates `size + 1` bytes from Coherent's allocator and writes a trailing NUL byte.)*

### 1.3 Comparing Candidate Hook Points — Single Best Choice

| Candidate Hook Point | Pros | Cons | Verdict |
|---|---|---|---|
| **1. `cohtml::ResourceLoader::ResourceLoader` (`0x6009b84`) → wrap `IAsyncResourceHandler*`** | **Exported `.dynsym` (`dlsym`, zero sigs)**; **zero struct offsets**; called once at `SystemImpl` init (`0x61902a0`); serves virtual URLs (`ui://hbui/bematica.*`) with zero disk I/O AND patches real Mojang files (`ui://hbui/index.html`) via a tiny `PatchingResourceResponse` proxy even when loaded asynchronously on `Gameface Resource Thread`; respects user resource packs. | Does not intercept C++ `hbui/routes.json` (rarely needed — see §2.3). | **BEST SINGLE HOOK POINT** |
| **2. `cohtml::ResourceRequestJob::Finish` (`0x601310c`)** | Exported `.dynsym`; sees completed response buffer right before delivery. | Requires reading private `ResourceRequestJob` field offsets (`+0x10` request, `+0xe8` body, `+0xf0` size, `+0x150` null-term); virtual files (`ui://hbui/bematica.js`) first suffer a Mojang 404 lookup and `Status::Failure` before we rewrite them. | Good backup, strictly inferior to #1 |
| **3. `cohtml::ViewImpl::AddInitialScript` (`0x62b649c`)** | Exported `.dynsym`; can append bootstrap JS directly without touching `index.html`. | JS-only: cannot serve virtual `.css` or `.png` assets (needed for Inbox icons/banners without hooking `OreUI::ResourceRegistry`), and cannot patch Mojang `.html`/`.js`/`.css` bytes if ever needed. | Useful optional complement, not a replacement for #1 |
| **4. `OreUI::CompositeResourceHandler::OnResourceRequest` (`0xb380924`)** | Same semantic layer as #1. | **Unexported / stripped** — requires fragile signature scanning every Minecraft update. | Inferior to #1 |
| **5. `AAssetManager_open` / `AAsset_read`** | Public NDK symbols. | Fires for every game texture, shader, and sound across all threads; misses active resource packs; cannot cleanly serve virtual files without faking `AAsset*` handles across `AAsset_getLength64`/`AAsset_seek64`/`AAsset_close`. | **Do not use** |

### 1.4 How the Winning Hook Works (`BematicaResourceHandler` + `PatchingResourceResponse`)

1. Resolve `_ZN6cohtml14ResourceLoaderC2EPNS_21IAsyncResourceHandlerEbPNS_10SystemImplE` (`0x6009b84`, C1 and C2 share the same address) via `dlsym` and install one inline hook.
2. When `SystemImpl::SystemImpl` calls `ResourceLoader(loader, mojHandler, flag, sys)`:
   - Store `mojHandler` inside a static `BematicaResourceHandler : public cohtml::IAsyncResourceHandler` wrapper and pass `&gWrapper` to the original constructor.
   - `OnResourceStreamRequest` and `OnAbortResourceRequest` forward straight to `mojHandler`.
3. Inside `BematicaResourceHandler::OnResourceRequest(const IAsyncResourceRequest* req, IAsyncResourceResponse* resp)`:
   - Read `const char* url = req->GetAbsoluteURL();` (safe virtual call at `vptr + 0x20`).
   - **Virtual mod files** (e.g. `ui://hbui/bematica.js`, `ui://hbui/bematica.css`, `ui://hbui/bematica/icon.png`, `ui://hbui/bematica/img/<hash>.png`):
     - Look up bytes in our mod's in-memory asset table / image cache.
     - Set `resp->SetStatus(200);` (and `resp->SetHeader("Content-Type", mime);`), allocate `void* dst = resp->GetSpace(len);`, `memcpy(dst, bytes, len);`, call `resp->Finish(Success);`, and return immediately. Mojang's handler never sees the request.
   - **Patched Mojang HTML** (`strcmp(url, "ui://hbui/index.html") == 0`, and optionally `ui://hbui/gameplay.html`):
     - Allocate a small `new PatchingResourceResponse(resp, patchIndexHtml)` implementing `cohtml::IAsyncResourceResponse`:
       - `GetSpace(n)` resizes an internal `std::string buf_(n, '\0')` and returns `buf_.data()`.
       - `SetStatus`, `SetResponseURL`, `SetHeader`, `SignalProgress` forward directly to `realResp_`.
       - `Finish(status)`: if `status == Success && !buf_.empty()`, runs `patchIndexHtml(buf_)` (inserts `<script src="/hbui/bematica.js"></script>` before the first `<script` tag and `<link href="/hbui/bematica.css" rel="stylesheet">` before `</head>`; if neither marker is found, falls back to untouched `buf_`). Copies the result into `realResp_->GetSpace(out.size())`, calls `realResp_->Finish(status)`, and `delete this;`.
     - Forward `mojHandler->OnResourceRequest(req, proxy)`. (Works identically whether Mojang completes synchronously or asynchronously on `"Gameface Resource Thread"`.)
   - **All other URLs (99.9% of traffic):** Direct passthrough `mojHandler->OnResourceRequest(req, resp);` with zero allocations.

---

## 2. JS ↔ Native Communication, Facets, and Route Registration

### 2.1 How Ore UI JS Talks to Native C++ (Verified from `index-*.js` & `libminecraftpe.so`)

Mojang embeds Coherent's `cohtml.js` at `.rodata` `0x252ea60` and registers it via `ViewImpl::AddInitialScript` (`0x62b649c`) in `0x92fb728` before calling `LoadURL`. As a result, **`window.engine` is already live before any `<script>` tag in `index.html` runs**.

Ore UI builds four protocols on top of `window.engine` and Coherent's global binder:

1. **Facets (`index-*.js` @ `305339`, C++ registration `0x8c5d588`):**
   - JS subscribes with `engine.on("facet:updated:<name>", cb)` + `engine.on("facet:error:<name>", errCb)` and sends `engine.trigger("facet:request", name, name, {})` (and `engine.trigger("facet:discard", name)` on unmount).
   - Native registers facets in `VanillaFacetRegistry` (`0x8c62828`, vector stride `0x50` `{std::string name, int scope, std::function<unique_ptr<IFacet>()>}`), copies them per-view in `0x8c56280` → `0x8c5c6ac`, and binds `"facet:request"` / `"facet:discard"` in `0x8c5d588` via `view->RegisterForEvent` (`vtable +0x1b8`, `0x62b9bf8`).
   - Example facet names: `vanilla.inbox` (`0x252a284`), `vanilla.inGame`, `vanilla.levelInfo`, `vanilla.developerOptionsFacet`, `vanilla.createNewWorld`.
2. **Queries (`index-*.js` @ `305700`, e.g. Ore UI Settings):**
   - JS subscribes with `engine.on("query:subscribed/" + subId, cb)` + `engine.on("query:updated/" + subId, cb)` and triggers `engine.trigger("query:subscribe/<queryName>", subId, ...args)` (unsubscribe via `engine.trigger("query:unsubscribe", subId)`).
   - Example query names in Ore UI Settings: `vanilla.menus.settingsGroupQuery` (`0x223eab4`), `vanilla.menus.settingsGroupInfoQuery`, `vanilla.menus.settingsActionQuery`, `vanilla.menus.settingsBooleanQuery`, `vanilla.menus.settingsNumberQuery`.
3. **Commands (`index-*.js` @ `305850`, C++ registration `0x8c7616c`):**
   - Native binds a global object **`window.__commands__`** (`0x1f4751c`) via `ViewBinder::SetAsGlobal("__commands__", ...)` (`0x8c7616c`).
   - JS invokes commands via `window.__commands__[groupName][methodName].callable(...args)` (e.g., `window.__commands__["vanilla_menus_invoke_action_settings"]["invokeAction"].callable(settingId)`, string `0x1f6b6e5`).
4. **Router (`index-*.js` @ `513817`, C++ registration `0x8c742fc`):**
   - JS triggers `core:router:push` (`0x1f6adb9`), `core:router:replace` (`0x2171117`), `core:router:back` (`0x1f8cadf`), `core:router:go` (`0x1f27323`), `core:router:requestState` (`0x22620d7`).
   - Native pushes state changes via `core:router:changed` (`0x214c21a`) with `{ length, action, history }`.
   - If React finds no matching `<Vo route="...">`, JS triggers `core:routing:not-found` (`0x2194a46` → `0x92f8aa4`).

### 2.2 Cleanest Native Bridge for BE-Matica (Zero Mojang ABI!)

Do **not** hook Mojang's unexported `VanillaFacetRegistry` (`0x8c62828` — private `std::vector`/`std::function` ABI). Instead, bind mod calls directly on Coherent's exported `ViewImpl` + `Detail::ViewBinder`:

1. **Hook exported `cohtml::ViewImpl::RegisterForEvent`** (`_ZN6cohtml8ViewImpl16RegisterForEventEPKcPNS_13IEventHandlerE`, `0x62b9bf8`) and **`cohtml::ViewImpl::~ViewImpl`** (`_ZN6cohtml8ViewImplD2Ev`).
2. Whenever Minecraft calls `view->RegisterForEvent("facet:request", ...)` (which runs on `IViewListener::OnReadyForBindings` for every Ore UI view, after `ViewBinder` is initialized!), immediately register our mod calls on `view` using `cohtml::ViewImpl::BindCall` (`0x62ba5b0`):
   - `bematica:openPanel` — opens BE-Matica's native panel (optionally with a tab string arg)
   - `bematica:getInboxData` — returns our `modnews` categories + messages as a JSON string
   - `bematica:inboxAction` — receives `{action: "read"|"delete"|"markAllRead", id}` from JS and persists `news_state.json`
   - `bematica:openUrl` — opens an `https://` URL via Android JNI `Intent.ACTION_VIEW` (validating scheme first)
3. **CRITICAL allocator rule:** Every `IEventHandler` instance passed to `BindCall` / `RegisterForEvent` is owned and later destroyed by Coherent using `cohtml::IEventHandler::operator delete` (`0x5a02958`). We **must** allocate our handler subclass using exported **`cohtml::IEventHandler::operator new(size_t)` (`0x5a0290c`)** — never standard `new`!
4. **Reading args & returning JSON strings (`IEventHandler::Invoke(ArgumentsBinder* binder)`):**
   Verified from Mojang's own `"facet:request"` handler (`0x8c85d3c`, vtable `0x13a55290`) and exported `cohtml::Detail::ViewBinder` methods:
   ```cpp
   // Exact cohtml::IEventHandler vtable layout (verified @ 0x13a55290):
   //   [0] ~D2, [1] ~D0, [2] void Invoke(void* argumentsBinder),
   //   [3] const void* GetTarget() const { return nullptr; },
   //   [4] void SetTarget(void*) {}
   void Invoke(void* binder) override {
       const char* argPtr = nullptr; size_t argLen = 0;
       if (void* arg0 = ViewBinder_GetArgument(binder, 0)) {      // 0x62979d0
           ViewBinder_Read(arg0, argPtr, argLen);                 // 0x628e578
       }
       std::string json = handleCall(argPtr ? std::string(argPtr, argLen) : "");
       if (void* res = ViewBinder_ResultBegin(binder)) {          // 0x62975d4
           ViewBinder_Bind(res, json.c_str());                    // 0x628ae40
           ViewBinder_ResultEnd(binder);                          // 0x6297784
       }
       // Or for void calls (e.g. bematica:openPanel):
       // ViewBinder_ResultVoid(binder);                          // 0x62977b8
   }
   ```
5. **Pushing live updates from native → JS:**
   Queue JSON strings from background threads into a mutex-guarded queue and drain them on the UI thread inside a lightweight hook on **`cohtml::ViewImpl::Advance(double)` (`0x62ad5fc`)** using either:
   - `ViewBinder_BeginEvent(ViewImpl_GetBinder(view), "bematica:newsUpdated", 1)` (`0x62912e0`) → `ViewBinder_Bind(binder, json.c_str())` → `ViewBinder_EndEvent(binder)` (`0x629178c`), **or**
   - `ViewImpl_ExecuteScript(view, ...)` (`0x62b6088`).
   JS listens with `window.engine.on("bematica:newsUpdated", (jsonStr) => ...)`.

**Cross-version `dlsym` verification (all 21 symbols verified identical across 3 Bedrock releases):**

| Symbol (exact `.dynsym` name) | `1.26.52.3` | `1.26.60.4` | `1.26.70.3` |
|---|---:|---:|---:|
| `_ZN6cohtml14ResourceLoaderC2EPNS_21IAsyncResourceHandlerEbPNS_10SystemImplE` | `0x6ad1b04` | `0x6e401e4` | `0x6009b84` |
| `_ZN6cohtml14ResourceLoader17LoadResourceAsyncE...` | `0x6ad2518` | `0x6e40bf8` | `0x600a598` |
| `_ZN6cohtml18ResourceRequestJob8GetSpaceEy` | `0x6ada744` | `0x6e48e24` | `0x60127c4` |
| `_ZN6cohtml18ResourceRequestJob6FinishENS_22IAsyncResourceResponse6StatusE` | `0x6adb08c` | `0x6e4976c` | `0x601310c` |
| `_ZN6cohtml8ViewImpl16RegisterForEventEPKcPNS_13IEventHandlerE` | `0x6d81b78` | `0x70f0258` | `0x62b9bf8` |
| `_ZN6cohtml8ViewImpl8BindCallEPKcPNS_13IEventHandlerE` | `0x6d82530` | `0x70f0c10` | `0x62ba5b0` |
| `_ZN6cohtml8ViewImpl13ExecuteScriptEPKc` | `0x6d7e008` | `0x70ec6e8` | `0x62b6088` |
| `_ZN6cohtml8ViewImpl16AddInitialScriptEPKc` | Present | Present | `0x62b649c` |
| `_ZN6cohtml8ViewImpl9GetBinderEv` / `Advance` / `~ViewImpl` | Present | Present | `0x62bcd00` / `0x62ad5fc` |
| `_ZN6cohtml13IEventHandlernwEm` / `dlEPv` | Present | Present | `0x5a0290c` / `0x5a02958` |
| `_ZN6cohtml6Detail10ViewBinder{GetArgument,Read,ResultBegin,Bind,ResultEnd,ResultVoid,BeginEvent,EndEvent}` | **21/21 Present** | **21/21 Present** | **21/21 Present** |

### 2.3 Can Injected JS Register New Routes / Screens?

**Yes — with three distinct patterns (ranked cleanest to most invasive):**

1. **Parameterized sub-routes on existing Ore UI screens (Recommended — zero router hooks):**
   - `/inbox/:tab?` and `/message/:messageId/:instanceId?` accept **any** `:tab` / `:messageId` string natively in both C++ `OreUI::Router` and React (`index-*.js`).
   - `/oreui-settings/:tab?/:sideEffect?/:id?` accepts **any** `:tab` string natively (e.g., `/oreui-settings/bematica`).
2. **Virtual JS-managed screens / overlay portals (Recommended for custom standalone BE-Matica screens):**
   - Intercept `window.engine.trigger("core:router:push", path)` for `/bematica*` (or open on a button click) and mount a standalone DOM root into `document.body` styled with the page's already-loaded `menus-theme-*.css` variables and `Minecraft Seven v2` / `Minecraft Ten v2` fonts, closing on `core:touchdevice:back` / `Escape`. Requires **zero** `routes.json` or React fiber patching.
3. **Full C++ first-class route (Not recommended):**
   - Requires an unexported C++ hook on `0x9352244` (or `0x937cd38` when reading `hbui/routes.json`) to append a route entry to `routes.json`, plus suppressing `core:routing:not-found` in JS and rendering a custom view when `core:router:changed` reports that pathname. Unnecessary given options 1 and 2.

---

## 3. Concrete Minimal PoC Plan

### 3.1 PoC (a): "BE-Matica" Button in Ore UI Settings (`/oreui-settings`) — and Pause Screen Reality Check

**Pause screen reality check (verified in `1.26.70.3`):**
- `routes.json` contains **no** `/pause` route (only `/gameplay/pause-menu/debug-drawer`).
- `libminecraftpe.so` strings confirm `pause.pause_screen` (`0x2194a19`) and `/__bedrock__/pause_screen` (`0x21fa3d3`) — the Pause screen is still **Bedrock JSON UI**, not an Ore UI Gameface page.
- Therefore, an HBUI injection **cannot** add a button onto the legacy JSON UI Pause screen itself (that remains JSON UI or BE-Matica's existing overlay button). However, clicking **Pause → Settings** (or **Main Menu → Settings**) opens **Ore UI Settings (`/oreui-settings`)** inside `/hbui/index.html`, which **is** 100% HBUI and 100% data-driven!

**Exact zero-bundle-patch mechanism for Ore UI Settings (verified in `index-*.js` @ `1576750`, `1611305`, `1647744`):**
- `_ge` (`Settings` route) queries `vanilla.menus.settingsGroupQuery("settings-tabs-groups")` → `{ settings: [{ id, type: 6 (GroupInfo) }, ...] }`.
- Each group queries `vanilla.menus.settingsGroupInfoQuery(id)` → `{ name, description, state: 0 (Enabled) }` and `vanilla.menus.settingsGroupQuery(id)` → child items (`type: 4` = `Lme.Action`, rendered as a native Ore UI Settings button via `ufe[Lme.Action]` @ `1611305`).
- Each `Action` item queries `vanilla.menus.settingsActionQuery(id)` → `{ name, description, state: 0, actionLabel, actionType, confirmationRequest: null, asyncProgressInformation: null }`.
- Clicking the button invokes `window.__commands__["vanilla_menus_invoke_action_settings"]["invokeAction"].callable(id)`.

**Minimal PoC JS (`ui://hbui/bematica.js`, injected before `index-*.js`):**
1. Wrap `window.engine.on` and `window.engine.trigger` before `index-*.js` loads:
   - Track `query:subscribe/vanilla.menus.settingsGroupQuery` subscriptions:
     - When `args[0] === "settings-tabs-groups"`, append `{ id: "bematica_group", type: 6 }` to the delivered `data.settings` array.
     - When `args[0] === "bematica_group"`, immediately emit `{ settings: [{ id: "bematica_tab", type: 6 }] }` to the subscriber (do not forward to native).
     - When `args[0] === "bematica_tab"`, immediately emit `{ settings: [{ id: "bematica_open_panel", type: 4 }] }`.
   - Intercept `query:subscribe/vanilla.menus.settingsGroupInfoQuery` for `"bematica_group"` and `"bematica_tab"` → immediately emit `{ name: "BE-Matica", description: "Schematic overlay and tools", state: 0 }`.
   - Intercept `query:subscribe/vanilla.menus.settingsActionQuery` for `"bematica_open_panel"` → immediately emit `{ name: "BE-Matica Panel", description: "Open schematic manager, materials list, and placement settings", state: 0, actionLabel: "Open BE-Matica", actionType: -1, confirmationRequest: null, asyncProgressInformation: null }`.
2. Wrap `window.__commands__` (via an `Object.defineProperty(window, "__commands__", ...)` setter trap installed before `OnReadyForBindings` sets the global, or on `engine.on("Ready", ...)`):
   - Intercept `vanilla_menus_invoke_action_settings.invokeAction.callable(id)`: if `id === "bematica_open_panel"`, call `window.engine.call("bematica:openPanel", "settings")` and return; otherwise forward to Mojang's original callable.
3. On the native C++ side, `bematica:openPanel` closes/minimizes Settings (or toggles BE-Matica's native overlay panel flag on the UI thread).

**Result:** A 100% authentic Ore UI "BE-Matica" Settings tab + elevated Ore UI button with native focus rings, touch/gamepad navigation, and narration — **~60 lines of JS, 0 edits to `index-*.js`, 0 CSS hacks**.

---

### 3.2 PoC (b): "BE-Matica News" Category in Inbox (`/inbox`)

**Verified Inbox data flow (`index-*.js` @ `1049980`, `1061733`, `1079612`, `1092352`, `1096000`):**
- Both the **Main Menu Bell unread badge** and **`InboxRoute` (`/inbox/:tab?`)** and **`MessageRoute` (`/message/:messageId/:instanceId?`)** subscribe to `vanilla.inbox` via `window.engine.on("facet:updated:vanilla.inbox", cb)`.
- `h2` (`@1061733`) builds the Inbox sidebar dynamically from `data.categoryData`:
  - `categoryName` (unique ID, e.g. `"bematica_news"`), `localizedName` (verbatim sidebar label `"BE-Matica News"`), `imageUrl` (e.g. `"ui://hbui/bematica/icon.png"` served directly by our `BematicaResourceHandler`!), `unreadMessages` (lights up both sidebar red badge and Main Menu bell badge).
- `D1` (`@1050040`) matches every item in `data.inboxMessages` where `msg.inboxCategory === cat.categoryName` into **Recent** (`<= 7` days) vs **History** (`> 7` days).
- Clicking a message opens `/message/<id>/<instanceId>/`, which looks up the item in `inboxMessages` and renders it using Ore UI's built-in `ImageText` or `ImageThumbnailCTA` template (`R5` / `S5` / `u5` / `p5`).

**Minimal PoC JS (same `ui://hbui/bematica.js` preload):**
1. Fetch initial mod news JSON from native via `window.engine.call("bematica:getInboxData")` on `Ready` and listen for live pushes on `window.engine.on("bematica:newsUpdated", ...)` (when the background HTTP fetch of `https://projects.1mayer.com/news.json` finishes).
2. In our `window.engine.on("facet:updated:vanilla.inbox", origCb)` wrapper:
   - Save the latest Mojang `inboxFacet` object and registered callbacks (so when `bematica:newsUpdated` arrives later, we can re-invoke `origCb` immediately to refresh the bell badge & Inbox list without waiting for Mojang!).
   - Shallow-clone/proxy `inboxFacet` (never mutating Mojang's C++ host object directly):
     - `categoryData`: `[...modCategories, ...orig.categoryData]` (each with `imageUrl: "ui://hbui/bematica/icon.png"`).
     - `inboxMessages`: `[...modMessages, ...orig.inboxMessages]` — each synthetic message matches the verified JS schema (`id`, `instanceId: "bematica:" + id`, `inboxCategory: "bematica_news"`, `template: "ImageThumbnailCTA"` or `"ImageText"`, `title`, `sender`, `dateReceived` in epoch seconds, `dateString`, `content`, `read`, `invType: 0`, `invStatus: 0`, `style: 0`, `images: [{ id, isLoaded: true, nonAnimatedUrl: "ui://hbui/bematica/img/<hash>.png", animatedUrl: "" }]`, `buttons: [{ id, text, link, action: 1, openExternalLink: () => window.engine.call("bematica:openUrl", link) }]`, `items: []`).
     - `messagingServiceFailed`: `modCategories.length > 0 ? false : orig.messagingServiceFailed` (so mod news remains readable offline or without Xbox sign-in!).
     - Wrap `setNotificationRead(instanceId)`, `deleteNotification(instanceId)`, `markAllRead()`, `deleteAllRead()`, and `reportClick(id, instanceId, btnId)`: for `"bematica:*"` IDs, handle locally + call `window.engine.call("bematica:inboxAction", ...)` and re-emit updated facet to `origCb` without forwarding bogus IDs to Mojang!
3. Serve category icon PNG and downloaded banner/thumbnail PNGs directly from our `BematicaResourceHandler` under `ui://hbui/bematica/img/<sha256>.png` — **no `OreUI::ResourceRegistry` hook required** (note that `http://`/`https://` are disabled in Gameface release builds, so native downloads images to disk cache and serves them via `ui://hbui/bematica/img/...`).

### 3.3 Comparison: HBUI Runtime Injection vs. Native C++ `InboxFacet` Hooking (`research/inbox`)

Comparing directly against `docs/INBOX-RESEARCH.md` on branch `research/inbox`:

| Criterion | `research/inbox` (C++ `InboxFacet` Hooks) | `research/hbui-inject` (Gameface Resource + JS Shim) |
|---|---|---|
| **Native hooks required** | 4–7 **unexported** Mojang functions (`InboxFacet::update`, `BindCategoryData`, `BindInboxMessages`, `setNotificationRead`, etc.) found via `.rodata` string-anchor + ARM64 instruction decoding | **2 exported `.dynsym` Coherent SDK functions** (`ResourceLoader::ResourceLoader`, `ViewImpl::RegisterForEvent`) + optional `ViewImpl::Advance`/`~ViewImpl`, all plain `dlsym()` (21/21 identical across `1.26.52.3`–`1.26.70.3`) |
| **C++ struct layout coupling** | **High** — 5 Mojang C++ structs (`InboxMessageData` `0x340` B, `InboxCategoryData` `0x88` B, `MessageImage` `0xd8` B, `MessageButton` `0x68` B, `ResourcePath` `0x48` B) + `InboxManager` offsets (`+0x80`, `+0x210`, `+0x213`) | **Zero C++ struct offsets** — speaks plain JSON over `window.engine` |
| **`libMallocRedirect.so` allocator hazard** | Must use virtualized array callbacks + `dlsym("libMallocRedirect.so", "free")` for `ResourceRegistry` return values | **Zero Mojang heap interaction** — `GetSpace()` and `IEventHandler::operator new` use Coherent's own allocators; JS objects live in V8 GC |
| **Image serving** | Calls unexported `OreUI::ResourceRegistry::registerFile` (`0x937a8cc`) to mint `id://<N>` URLs | Directly serves `ui://hbui/bematica/img/<hash>.png` inside `BematicaResourceHandler::OnResourceRequest` |
| **External URL launch** | Reuses `MessageButton::openExternalLink()` (`0x96922c4` → `AppPlatform::launchUri`) automatically | Calls `bematica:openUrl` → Android JNI `Intent.ACTION_VIEW` (clean, version-independent) |
| **Offline / failed MessagingService** | Patches `*(uint8_t*)(InboxManager + 0x213) = 0` | 1 line in JS: `messagingServiceFailed: false` when mod news exists |
| **Scope beyond Inbox** | Inbox only | **Reusable UI injection platform** for Inbox, Ore UI Settings, Main Menu, custom panels, and future Ore UI screens |
| **Main risk** | Breaks whenever Mojang reorders/resizes any of the 5 `Inbox*` C++ structs or `InboxManager` fields | Breaks if Mojang renames JS facet/query fields (`categoryData`, `inboxMessages`) or stops exporting `cohtml::*` `.dynsym` symbols (low; trivially fail-closed in JS) |

**Verdict:** Keep `research/inbox`'s **feed schema (`https://projects.1mayer.com/news.json`), disk image cache, version-gating, and `news_state.json` persistence** — they are 100% reusable — and **drive the Inbox UI via `research/hbui-inject`'s 2-hook `dlsym` Gameface bridge instead of the 4–7 unexported `InboxFacet` C++ struct hooks**. It eliminates every C++ struct offset, eliminates `libMallocRedirect.so` allocator risk, eliminates the `ResourceRegistry` hook, and gives BE-Matica Ore UI Settings + future Ore UI screen injection for free.

---

## 4. Version Fragility, Crash Safety, and Fallback Strategy

### 4.1 Version Fragility Analysis

| Surface | Stability | Mitigation |
|---|---|---|
| **Hashed chunk names** (`index-<20hex>.js`, `menus-theme-<20hex>.css`) | **Changes every build** | **Never targeted.** Only unhashed `ui://hbui/index.html` is patched (inserting `<script src="/hbui/bematica.js">` before `<script` and `<link>` before `</head>`). All UI hooks operate on semantic runtime contracts (`facet:updated:vanilla.inbox`, `query:subscribe/vanilla.menus.settings*`, `window.__commands__`), never minified identifiers or CSS module hashes. |
| **Exported `cohtml::*` `.dynsym` symbols** | **Very High** (21/21 verified identical across `1.26.52.3`, `1.26.60.4`, `1.26.70.3`) | Resolve every symbol dynamically via `dlsym()` at init. If any required symbol is missing, disable HBUI injection cleanly (fail-closed) without installing partial hooks. |
| **Coherent virtual table layouts** (`IAsyncResourceHandler`, `IAsyncResourceResponse`, `IEventHandler`) | **High** (Coherent Gameface public C++ ABI, stable across 1.26.x) | Verify `IAsyncResourceRequest::GetAbsoluteURL` returns a plausible scheme prefix (`ui://`, `pack://`, `id://`) on first call before enabling patching; disable on anomaly. |
| **Ore UI JS contract names** (`vanilla.inbox`, `categoryData`, `inboxMessages`, `vanilla.menus.settingsGroupQuery`) | **High** (shared between C++ and JS across releases) | Feature-detect object shapes in JS (`Array.isArray(data?.categoryData) && Array.isArray(data?.inboxMessages)`) before merging; pass original data untouched if a field is missing or renamed. |
| **Mojang's unexported `libminecraftpe.so` internals** | **Not used** | Zero pattern scans, zero C++ struct offsets. |

### 4.2 Crash Safety Rules

1. **Coherent allocator ownership (`IEventHandler`):** Always allocate custom `IEventHandler` subclasses via `dlsym`'d `_ZN6cohtml13IEventHandlernwEm` (`0x5a0290c`) so Gameface's `operator delete` (`0x5a02958`) frees them from the matching heap. Never mix Bionic `new`/`delete` with Coherent or `libMallocRedirect.so` heaps.
2. **Thread safety on `Gameface Resource Thread`:** `BematicaResourceHandler::OnResourceRequest` and `PatchingResourceResponse::GetSpace`/`Finish` run asynchronously across `"Gameface Resource Thread"` and worker tasks. Guard shared image/asset lookup tables with `std::shared_mutex`, keep each `PatchingResourceResponse` strictly owned by its single request (self-deleting inside `Finish`), and never touch `cohtml::ViewImpl*` from a resource thread.
3. **`ViewImpl*` lifetime & UI-thread affinity:** Track active `ViewImpl*` pointers in a mutex-protected set; add in `RegisterForEvent("facet:request", ...)` and erase in a hook on `cohtml::ViewImpl::~ViewImpl`. Only call `ViewImpl::GetBinder()` / `BeginEvent()` / `ExecuteScript()` on the UI thread inside `cohtml::ViewImpl::Advance(double)` (`0x62ad5fc`).
4. **JS exception sandboxing:** Wrap every hook inside `bematica.js` (`window.engine.on`, `window.engine.trigger`, `window.__commands__` proxy, and every callback) in `try { ... } catch (e) { console.warn("[bematica]", e); return orig(...args); }` so an unexpected Mojang change can **never** break Ore UI boot, Main Menu, Settings, or Inbox rendering.
5. **Re-entrancy & duplicate-mod guard:** Guard `bematica.js` with `if (window.__bematicaLoaded) return; window.__bematicaLoaded = true;`, and guard `index.html` patching against double-injection (check `buf.find("bematica.js") == npos`).

### 4.3 Graceful Fallback When Patch Targets Aren't Found

Every layer degrades independently to zero-impact passthrough:
- **Missing `dlsym` symbol:** Log one warning (`hbui_inject: symbol X missing, disabled`), install zero hooks; BE-Matica's native overlay button and panel continue working identically to today.
- **Unexpected `index.html` format** (no `<script` or `</head>` marker): `PatchingResourceResponse::Finish` forwards Mojang's original unmodified bytes verbatim to `realResp_`.
- **`window.engine` missing or Ore UI schema changed:** `bematica.js` logs a warning and leaves `engine.on`/`trigger`/`__commands__` untouched; Inbox and Settings render 100% vanilla Mojang UI with zero breakage.
- **Offline / bad `news.json` / corrupt image:** Native validates `https://` URLs, caps JSON (≤ 256 KiB) and images (≤ 2 MiB + magic bytes), and returns `[]` or cached bundled icon on failure — never stalling Gameface resource loading.
