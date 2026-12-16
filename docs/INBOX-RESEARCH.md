# Built-In Inbox Injection Research (Minecraft Bedrock 1.26.70.3)

**Goal:** Determine how Minecraft Bedrock renders and populates its built-in Main Menu Inbox screen, identify the smallest crash-safe client-side hook to inject custom categories and news messages (e.g. **"BE-Matica News"**), understand how the screen loads images and opens links, evaluate risks, and design a small reusable shared library (`modnews`) fed by `https://projects.1mayer.com/news.json`.

**Clean-room scope & inspected artifacts:**
- **Binary:** Official Minecraft Bedrock Android arm64 `1.26.70.3` (`libminecraftpe.so` + `libMallocRedirect.so` + `libc++_shared.so` from `arm64.apk`). All addresses below are **unbased ELF virtual addresses** (Ghidra `FUN_` names equal ELF vaddr `+ 0x100000`).
- **Assets:** Official Minecraft Bedrock `split_install_pack.apk` (`assets/assets/gui/dist/hbui/index-*.js`) for the Ore UI `/inbox` and message-details routes.
- **No third-party clients or mods were downloaded, decompiled, or inspected.**

---

## 1. UI System, Data Path & C++ Structs

### 1.1 UI System: 100% Ore UI (Coherent Gameface Facet `vanilla.inbox`)

The Inbox screen is rendered entirely by **Ore UI** (Coherent Gameface / hbui web bundle in `assets/assets/gui/dist/hbui/index-*.js`), **not** legacy JSON UI:

- **Routes:** `/inbox` (`InboxRoute`), `/inbox/:tab`, `/inbox-settings` (`InboxSettingsRoute`), and `/message/...` (`InboxMessageDetailsRoute`).
- **Facet:** `vanilla.inbox` (`0x252a284`), registered in the Ore UI facet registry (`0x8c62828`, factory closure vtable `0x13a55b10`, ctor lambda `0x8c8b488`).
- **Main Menu Bell Integration:** The Main Menu `InboxButton` component also subscribes directly to `vanilla.inbox` and sums `categoryData[i].unreadMessages` across all categories (respecting `settings.showMessageBadges` / `settings.showInvitesBadges`). That means:
  1. `InboxFacet` is instantiated right on the Main Menu (not only after clicking the bell).
  2. Any custom category we expose with `unreadMessages > 0` automatically lights up the Main Menu bell unread badge.
- **Native Dynamic Category Support:** In `index-*.js`, the sidebar builder iterates `categoryData` dynamically without hardcoding a fixed category enum:
  - `displayName`: uses `category.localizedName` directly if non-empty, otherwise falls back to localization key `InboxRoute.<categoryName>`.
  - `imageUrl`: uses `category.imageUrl` directly if non-empty, otherwise falls back to the built-in icon for `"news"`, `"invites"`, `"realms"`, `"marketplacepass"`, or `"feedback"`.
  - Message grouping: messages are matched to categories by `msg.inboxCategory === cat.categoryName` and bucketed into **Recent** (`nowDays - floor(dateReceived / 86400) <= 7`) vs **History** (`> 7 days`), or **Sentiment** if `template === "SentimentQuestion"`.

### 1.2 End-to-End Data Path

```
Minecraft Messaging Service (HTTPS JSON, PlayFab/Xbox Authorization + Session-Id + ContinuationToken)
  │   (Response keys: inboxSummary, inboxSettings, categories, messages, continuationToken)
  ▼
PlayerMessagingService (in-memory vectors: categories @ +0x100 [0x90 B], messages @ +0x118 [0x2b8 B])
  │   Disk I/O: ONLY <storage>/MessagingService/<xuid_or_nobody>/session_data (mSessionID + continuationToken)
  │             and <storage>/MessagingService/<xuid_or_nobody>/Images/ (downloaded image files)
  │   NOT cached on disk: message and category JSONs live in RAM only.
  ▼
InboxManager (owned by InboxFacet at *(InboxFacet + 0x18))
  │   - 0x979b740: refreshes from PlayerMessagingService + Realm/Game Invites
  │   - 0x979bf4c: converts PlayerMessagingService messages (0x2b8 B) → InboxMessageData (0x340 B) via 0x97b83c8
  │   - 0x979c420: converts categories (0x90 B) → InboxCategoryData (0x88 B), resolving local icon paths
  │                through ResourceRegistry (*(InboxManager + 0x80))->vtable[+0x10] (0x937a8cc)
  ▼
InboxFacet ("vanilla.inbox", vtable 0x13b14df0)
  │   - +0x18: InboxManager* (shared_ptr control block @ +0x20)
  │   - +0x28: bool marketplacePassSubscriber
  │   - +0x30: std::vector<InboxMessageData>  mMessages        (getter 0x979710c: add x0, x0, #0x30; ret)
  │   - +0x48: std::vector<InboxCategoryData> mCategories      (getter 0x9797120: add x0, x0, #0x48; ret)
  │   - +0x60: std::vector<InboxMessageData>  mPrevMessages    (kept alive across Coherent model updates)
  │   - +0x78: std::vector<InboxCategoryData> mPrevCategories  (kept alive across Coherent model updates)
  │   - vtable +0x20 (0x97ab07c): register Coherent type via InboxFacet::CoherentBind (0x9796c20)
  │   - vtable +0x28 (0x97ab164): emit "facet:updated:vanilla.inbox" to Coherent JS via 0x9796c20
  │   - vtable +0x30 (0x979d968): update() — checks InboxManager dirty flag (+0x210), calls _syncFacetData
  │                               (0x979a95c), returns bool dirty (true triggers vtable +0x28 emitUpdate)
  ▼
Coherent Gameface Binder → Ore UI React/Solid Signals (/inbox & /message/:id)
```

> **Note on `vanilla.playermessagingservice` (`0x252a15c`, binder `0x978a9f0`):** This is a separate facet backed by the same `PlayerMessagingService` that drives full-screen login announcement modals (`/announcement-modal`) and toast notifications. The Inbox screen does **not** read it; it exclusively reads `vanilla.inbox`.

### 1.3 Verified C++ Struct Layouts (Android arm64, `1.26.70.3`, libc++ ABI)

All `std::string` fields use standard Android NDK `libc++` (`std::__ndk1::basic_string<char>`, 24 bytes: SSO inline when `(byte0 & 1) == 0`, length `byte0 >> 1`, chars at `+1`; long mode when `(byte0 & 1) == 1`, `{cap, size, ptr}`). All `std::vector<T>` fields are 24 bytes `{T* begin, T* end, T* cap}`.

#### `OreUI::ResourcePath` — `0x48` (72 bytes)
Constructed by `0x937654c`; bound to Coherent by `0x93764c0`.

| Offset | Size | Field | Notes |
|---:|---:|---|---|
| `+0x00` | `0x18` | `std::string mId` | Numeric registry ID (e.g. `"42"`) |
| `+0x18` | `0x18` | `std::string mUrl` | **Only field read by Coherent** (`0x93764c0` binds `c_str()` directly), e.g. `"id://42"` |
| `+0x30` | `0x18` | `std::string mFallbackPath` | Original path string |

#### `InboxCategoryData` — `0x88` (136 bytes)
Bound by `0x9798aa8`; destroyed by `0x97b417c`.

| Offset | Size | Field | Type | Notes |
|---:|---:|---|---|---|
| `+0x00` | `0x18` | `categoryName` | `std::string` | Stable ID matched against `InboxMessageData::inboxCategory` (e.g. `"bematica_news"`) |
| `+0x18` | `0x18` | `localizedName` | `std::string` | Sidebar label shown verbatim if non-empty (e.g. `"BE-Matica News"`) |
| `+0x30` | `0x08` | `unreadMessages` | `uint64_t` | Unread count badge in sidebar & Main Menu bell |
| `+0x38` | `0x01` | `canDeleteMessages` | `bool` (+7 pad) | Checked by `deleteNotification` / `deleteAllRead` |
| `+0x40` | `0x48` | `imageUrl` | `OreUI::ResourcePath` | Sidebar icon URL (`+0x58` is the bound `mUrl` string, e.g. `"id://12"`) |

#### `MessageImage` — `0xd8` (216 bytes)
Bound by `0x9691e44` (`"MessageImage"`); constructed by `0x9692c28`; destroyed by `0x9693bc4`.

| Offset | Size | Field | Type | Notes |
|---:|---:|---|---|---|
| `+0x00` | `0x18` | `id` | `std::string` | Image identifier (e.g. `"banner"`) |
| `+0x18` | `0x48` | `animatedUrl` | `OreUI::ResourcePath` | Bound via `+0x30`. Used when UI animations enabled (`X0` prefers `gifSrc` if non-empty) |
| `+0x60` | `0x48` | `nonAnimatedUrl` | `OreUI::ResourcePath` | Bound via `+0x78`. Primary static image (`PNG`/`JPEG`/`WebP`) |
| `+0xa8` | `0x01` | `isLoaded` | `bool` (+7 pad) | **Must be `true`** — JS checks `images[i]?.isLoaded` before rendering the image |
| `+0xb0` | `0x18` | `mRegistry` | `NonOwnerPtr<ResourceRegistry>` | `{bool* valid, control_block*, ResourceRegistry*}`; null-safe in `~MessageImage` (`0x9693bc4`) |
| `+0xc8` | `0x10` | `imageSize` | `std::optional<{int32 w, int32 h}>` | `w` @ `+0xc8`, `h` @ `+0xcc`, `has_value` @ `+0xd0` (`"MessageImageDimensions"`, `0x9691d0c`) |

#### `MessageButton` — `0x68` (104 bytes)
Bound by `0x969206c` (`"MessageButton"`).

| Offset | Size | Field | Type | Notes |
|---:|---:|---|---|---|
| `+0x00` | `0x18` | `id` | `std::string` | Button ID passed to `reportClick` |
| `+0x18` | `0x18` | `text` | `std::string` | Primary CTA button label (e.g. `"Download Update"`) |
| `+0x30` | `0x18` | `description` | `std::string` | Subtitle text (used by `ContentListWithCTA` items) |
| `+0x48` | `0x18` | `link` | `std::string` | External URL (`https://...`) or internal Ore UI route (`/settings`, `/play`) |
| `+0x60` | `0x04` | `action` | `int32_t` (+4 pad) | `0 = NONE`, `1 = EXTERNAL`, `2 = INTERNAL` |
| *method* | — | `openExternalLink()` | `0x96922c4` | If `action == 1`, calls `AppPlatform::launchUri(this->link)` (vtable `+0x6d0`) natively! |

#### `MessageItem` — `0x170` (368 bytes)
Bound by `0x9692478` (`"MessageItem"`, used only by `ContentListWithCTA` / `ContentListNoCTA` templates).
- `+0x00`: `std::string id` (`0x18`), `+0x18`: `MessageImage image` (`0xd8`), `+0xf0`: `MessageButton button` (`0x68`), `+0x158`: `std::string discountText` (`0x18`).

#### `InboxMessageData` — `0x340` (832 bytes)
Bound by `0x9798240`; copy-constructed by `0x979cd74`; destroyed by `0x97b4210`.

| Offset | Size | Field | Type | Notes |
|---:|---:|---|---|---|
| `+0x00` | `0x18` | `id` | `std::string` | Logical message ID (used in `/message/:id` route) |
| `+0x18` | `0x18` | `worldId` | `std::string` | Invites only; empty for news |
| `+0x30` | `0x08` | `dateReceived` | `int64_t` | Unix timestamp in **seconds** (determines Recent ≤ 7d vs History) |
| `+0x38` | `0x18` | `dateString` | `std::string` | Pre-formatted display date shown in list & details (e.g. `"Dec 17, 2026"`) |
| `+0x50` | `0x18` | `title` | `std::string` | Headline in message list and details header |
| `+0x68` | `0x20` | `subtitle` | `std::optional<std::string>` | `has_value` @ `+0x80` (`GameDrop` template only) |
| `+0x88` | `0x18` | `worldName` | `std::string` | Invites only; empty for news |
| `+0xa0` | `0x18` | `sender` | `std::string` | Shown as `"From: <sender>"` in details and secondary line in list |
| `+0xb8` | `0x18` | `senderXuid` | `std::string` | Empty for news |
| `+0xd0` | `0x88` | `senderProfileImage` | profile image struct | Bound via `+0xe8` (`0x9376750`); zero-init (empty SSO strings) for news |
| `+0x158` | `0x18` | `content` | `std::string` | Body text rendered with `whiteSpace: "preWrap"` (newlines preserved!) |
| `+0x170` | `0x18` | `invitationId` | `std::string` | Empty for news |
| `+0x188` | `0x18` | `instanceId` | `std::string` | Unique instance key passed to `setNotificationRead` / `deleteNotification` (use `"modnews:<id>"`) |
| `+0x1a0` | `0x18` | `inboxCategory` | `std::string` | Must match `InboxCategoryData::categoryName` |
| `+0x1b8` | `0x18` | `template` | `std::string` | See supported templates below |
| `+0x1d0` | `0x10` | `expiryDaysLeft` | `std::optional<double>` | `has_value` @ `+0x1d8` (optional `"Ends soon"` badge) |
| `+0x1e0` | `0x01` | `read` | `bool` (+7 pad) | `false` shows unread indicator dot and triggers `setNotificationRead` on open |
| `+0x1e8` | `0x18` | `images` | `std::vector<MessageImage>` | 0, 1, or 2 images depending on template |
| `+0x200` | `0x18` | `buttons` | `std::vector<MessageButton>` | Primary CTA buttons rendered in left side panel |
| `+0x218` | `0x18` | `items` | `std::vector<MessageItem>` | Used only by `ContentListWithCTA` / `ContentListNoCTA` |
| `+0x230` | `0xb8` | `gamedrop` | `std::optional<GameDrop>` | `has_value` @ `+0x2e0` (`0` = empty) |
| `+0x2e8` | `0x28` | `sentimentQuestion` | `std::optional<SentimentQ>` | `has_value` @ `+0x308` (`0` = empty) |
| `+0x310` | `0x20` | `giftId` | `std::optional<std::string>` | `has_value` @ `+0x328` (`0` = empty) |
| `+0x330` | `0x04` | `invType` | `int32_t` | `0 = NONE` (news), `1 = REALMS`, `2 = GAME` |
| `+0x334` | `0x04` | `invStatus` | `int32_t` | `0 = NONE` (news) |
| `+0x338` | `0x04` | `style` | `int32_t` (+4 pad) | `0 = Default` (vanilla green CTA), `1 = Realms` (purple CTA) |

#### Supported Details Page Templates (`InboxMessageData::template`)
Verified from `I5` / `R5` / `S5` / `p5` / `u5` / `y5` in `index-*.js`:
- **`"ImageText"`** *(simplest)*: Left side panel shows 16:9 `images[0]` + title + `"From: <sender>"` + `dateString` + `buttons[]`; right scrollable pane shows multiline `content`.
- **`"ImageThumbnailCTA"`** *(best for release notes with hero banner)*: Right pane renders a **large 16:9 banner (`images[0]`) directly above `content`**, while left side panel renders thumbnail `images[1]` + metadata + `buttons[]`.
- **`"ContentListWithCTA"`**: Right pane renders `content` followed by clickable `items[]` rows (thumbnail + title + description + optional badge + action).

---

## 2. Smallest Crash-Safe Client-Side Hook & On-Disk Cache Verdict

### 2.1 Can a Mod Just Write an On-Disk Cache File Instead of Hooking?

**No.** Verified in `PlayerMessagingService` (`0xaa56834`, `0xaa62324`, `0xaa6317c`):
- The game's messaging directory is `<AppPlatform::getCurrentStoragePath()>/MessagingService/<xuid_or_nobody>/`.
- The **only** JSON file read/written there is `session_data`, containing strictly two fields: `mSessionID` (`0x1ff87e6`) and `continuationToken` (`0x1fefb45`).
- The `/Images/` subdirectory (`0x2550f01`) only caches downloaded image binaries keyed by URL hash via `0xab7ca10`.
- Inbox categories and messages are fetched live over HTTPS and held **only in memory** inside `PlayerMessagingService` → `InboxManager` → `InboxFacet`. Hooking is therefore required.

### 2.2 Critical Heap/Allocator Finding (`libMallocRedirect.so`)

Inspecting `arm64.apk` revealed that `libminecraftpe.so` links `libMallocRedirect.so` ahead of `libc.so`, exporting custom `malloc`/`free`/`realloc`/`calloc` symbols used by `libminecraftpe.so` and its `libc++_shared.so`. By contrast, BE-Matica's `scripts/build.sh` builds with Android NDK's default `c++_static` linked against Bionic `libc.so`.

**Consequence:** Directly appending mod-allocated `InboxMessageData` / `InboxCategoryData` structs into Minecraft's own `InboxFacet::mMessages` (`+0x30`) or `InboxFacet::mCategories` (`+0x48`) would cause `InboxFacet::_syncFacetData` (`0x979a95c`) or `~InboxFacet` (`0x97aaf0c`) to pass our Bionic-allocated heap buffers to `libMallocRedirect.so`'s `free()` — risking instant heap corruption / `SIGABRT`.

### 2.3 Recommended Hook Design: Virtualized Coherent Array Binders (4 Core Hooks)

Inspection of `BindInboxMessages` (`0x97ce69c`) and `BindCategoryData` (`0x97cef08`) shows that Coherent Gameface binds both vectors via a **virtualized array callback interface** (`Binder::TryBindArrayByRef` at `binder->vtable[+0x158]`, plus a simple `for`-loop fallback when binding by value in `emitUpdate` `0x97ab164`):

- `0x979710c` (`getInboxMessages`) and `0x9797120` (`getCategoryData`) are only **8 bytes (2 instructions)** — too short for an ARM64 16-byte inline trampoline.
- Instead, hooking **`BindInboxMessages` (`0x97ce69c`)** and **`BindCategoryData` (`0x97cef08`)** (both large virtual methods at property vtables `0x13b18028+0x18` and `0x13b18168+0x18`) lets us present a **read-only merged view** of `modItems + gameItems` directly to Coherent **without ever copying, mutating, or freeing Minecraft's vectors**:

| # | Target | ELF vaddr (1.26.70.3) | Hook Type | Role |
|---:|---|---|---|---|
| 1 | `InboxFacet::update` | `0x979d968` (`vtable 0x13b14df0 + 0x30`) | Vtable patch or inline | Captures `InboxManager*` (`this+0x18`) & `ResourceRegistry*` (`*(mgr+0x80)`), registers pending local images on UI thread, swaps double-buffered mod snapshot when `gModDirty` flips, clears `messagingServiceFailed` (`mgr+0x213`) if mod news exists, returns `true` so Ore UI calls `emitUpdate` (`0x97ab164`) |
| 2 | `BindCategoryData` | `0x97cef08` (`vtable 0x13b18168 + 0x18`) | Vtable patch or inline | Exposes `gActiveModCategories` (prepended so mod news appears first, or appended) + Minecraft's `*(facet+0x48)` using the same `arrayPtr` (`facet+0x48`) and our 4 tiny array callbacks (`readElem`, `updateElem`, `getLength`, `getElemPtr`) + fallback loop calling `0x9798aa8` |
| 3 | `BindInboxMessages` | `0x97ce69c` (`vtable 0x13b18028 + 0x18`) | Vtable patch or inline | Exposes `gActiveModMessages` + Minecraft's `*(facet+0x30)` via our 4 array callbacks + fallback loop calling `0x9798240` |
| 4 | `InboxFacet::setNotificationRead` | `0x979713c` | Inline hook | If `instanceId` starts with `"modnews:"`: marks read in local store, persists `news_state.json`, sets `gModDirty = true`, and returns **without** calling original (no bogus Mojang HTTP read-receipt!). Otherwise forwards to original |

**Optional polish hooks (same 10-line pattern):**
- `InboxFacet::markAllRead` (`0x9797ed0`): marks all mod news read locally + sets `gModDirty = true`, then forwards to original.
- `InboxFacet::deleteNotification` (`0x979787c`): if `instanceId` starts with `"modnews:"`, persists dismissal locally + sets `gModDirty = true` and skips original; otherwise forwards.
- `InboxFacet::deleteAllRead` (`0x9797f8c`): dismisses all read mod messages locally + sets `gModDirty = true`, then forwards.

**No hook needed for button actions (Requirement 2d):**
- When the user clicks a CTA button in `InboxMessageDetailsRoute`, JS executes:
  1. `vanilla.inbox.reportClick(msg.id, msg.instanceId, btn.id)` (`0x979818c` → `0xaa64f94`). Verified in `0xaa64f94`: it searches `PlayerMessagingService`'s vector (`+0x118`) and **silently returns (no-op, no network call)** when the message ID is absent.
  2. If `btn.action == 1` (`EXTERNAL`), JS calls `btn.openExternalLink()` (`0x96922c4`), which invokes `AppPlatform::launchUri(btn.link)` (vtable `+0x6d0`) and opens the HTTPS URL in Android's browser natively.
  3. If `btn.action == 2` (`INTERNAL`), JS navigates Ore UI via `history.push(btn.link)`.

### 2.4 Version-Resilient String-Anchored Discovery

Rather than relying purely on fragile prologue byte patterns, all hook addresses can be resolved from `.rodata` string anchors at startup:
1. Locate `"vanilla.inbox"` (`0x252a284`) + `"inboxMessages"` (`0x22ee01d`) → unique `ADRP+ADD` pair identifies `InboxFacet::CoherentBind` (`0x9796c20`).
2. Inside `CoherentBind`, read the adjacent `ADRP+ADD` targets paired with `"inboxMessages"` → property vtable (`+0x18` = `BindInboxMessages`), `"categoryData"` → property vtable (`+0x18` = `BindCategoryData`), and `"setNotificationRead"` / `"markAllRead"` / `"deleteNotification"` / `"deleteAllRead"` → handler addresses.
3. Find the `BL` into `CoherentBind` from `InboxFacet::registerType` (`0x97ab07c`), locate its pointer in `.data.rel.ro` (`InboxFacet` vtable `+0x20`), and read `+0x30` → `InboxFacet::update` (`0x979d968`).
4. Locate `"InboxCategoryData"` (`0x1ff5685`) → `0x9798aa8` and `"InboxMessageData"` (`0x21b6754`) → `0x9798240`.

---

## 3. Image Loading Pipeline (Local Files vs Remote URLs)

### 3.1 Remote `http://` / `https://` URLs Are Disabled in Release Ore UI

`OreUI::ResourceHandlerRouter` registration (`0xb383a74`, called by `0x8c82eb4`) registers the following URL schemes on Android release builds:

| Scheme | Registered in 1.26.70.3 Release? | Backing Handler |
|---|---|---|
| `ui://` | Yes (`0x13a54e50`) | Bundled `hbui/` assets |
| `pack://` | Yes (`0x13a54eb0`) | Active resource packs |
| **`id://`** | **Yes (`0x13a54ec8` → `0x93841b4`)** | **`OreUI::RegisteredResourceHandler` (local filesystem / pack / buffer registry)** |
| `qr://` | Yes (`0x13a54ee0`) | QR generator |
| `profile-img://` | Yes (`0x13a54ef8`) | Xbox profile images |
| `geo-item://`, `paperdoll://` | Conditional (`0x13a54f10`) | 3D item/avatar renders |
| `http://`, `https://` | **NO (`local_860 = nullptr` in `0x8c82eb4`)** | Disabled in production builds |
| `structure://`, `minimap://` | **NO (`nullptr` in `0x8c82eb4`)** | Disabled |

Putting `"https://projects.1mayer.com/banner.png"` directly into `imageUrl` or `nonAnimatedUrl` will fail in Coherent because no `https://` handler is registered.

### 3.2 How the Game Loads Inbox Images (and How Our Mod Should Reuse It)

Minecraft downloads remote Inbox images to disk first, then registers each local file path with `OreUI::ResourceRegistry::registerFile` (`0x937a8cc`, vtable `0x13ab0f20 + 0x10`), accessed directly on `InboxManager` via `(*(InboxManager + 0x80))->vtable[+0x10]`:

1. **Registration (`0x937a8cc`):**
   - Takes `const std::string& path`.
   - If `path[0] == '/'` (absolute path), stores it as variant index `0` (`AbsoluteFilePath`), deduplicated under `shared_timed_mutex` in a vector at `registry + 0xc0`, and returns an `OreUI::ResourcePath` whose `mUrl` (`+0x18`) is `"id://<index>"`.
2. **Serving (`0x9384884` → `0x9391e00` → `0x937d814` → `0x937cd38`):**
   - When Gameface requests `id://<index>`, `RegisteredResourceHandler` looks up the absolute path and opens it directly via `FileSystem::open(path, "rb")` (`0x937cd38`) with **no directory-prefix allowlist or sandbox restriction**.
   - Supported formats: raw **PNG, JPEG, GIF (animated!), WebP** streamed directly to Coherent's `IAsyncResourceResponse`, plus TGA decoded to RGBA.
3. **Practical workflow for our mod:**
   - **Bundled fallback icon:** Write/extract a small 32×32 or 64×64 PNG category icon into the mod's writable directory (e.g. `<storage>/be-matica/news-cache/icon.png`) on startup so the category icon renders immediately even offline.
   - **Remote banners/icons:** Background thread fetches `projects.1mayer.com/news.json`, downloads referenced image URLs (with `ETag`/`Cache-Control` or content-hash filenames) into `<storage>/be-matica/news-cache/<sha256>.png`, then signals `gModDirty = true`.
   - **UI-thread registration:** Inside `InboxFacet::update`, call `reg->vtable[+0x10](&tmpResPath, reg, &absFilePath)` (`0x937a8cc`). Copy out `tmpResPath.mUrl` (always short SSO like `"id://17"` — ≤ 22 bytes, zero heap allocation), and free `tmpResPath.mPath` (if heap-allocated) using `libMallocRedirect.so`'s `free` (`dlsym(dlopen("libMallocRedirect.so", RTLD_NOLOAD), "free")`) so zero bytes leak and allocators never mismatch!
   - Populate `MessageImage::nonAnimatedUrl.mUrl` (and `animatedUrl.mUrl` for GIFs or empty string for static images) with `"id://<N>"`, set `isLoaded = true`, and optionally set `imageSize = {w, h}`.

---

## 4. Risk Assessment

| Risk Area | Severity | Analysis & Mitigation |
|---|---|---|
| **Multiplayer / Anti-Cheat / Xbox Ban** | **None** | Strictly client-side menu UI (`vanilla.inbox`). Does not run in-world, sends zero game packets, and does not send fake telemetry/read-receipts to Mojang/PlayFab because `setNotificationRead`/`deleteNotification` are intercepted and `PlayerMessagingService::reportClick` (`0xaa64f94`) is a no-op for unknown message IDs. |
| **Heap / Allocator Mismatch (`libMallocRedirect.so`)** | **High if ignored → Zero with virtualized binders** | Never mutate `InboxFacet`'s own vectors or hand Bionic-allocated buffers to `libminecraftpe.so` destructors. Keep mod vectors owned exclusively by our mod and expose them via `BindCategoryData`/`BindInboxMessages`. Free `tmpResPath.mPath` returned by `0x937a8cc` via `libMallocRedirect.so`'s `free`. |
| **Thread Safety & Coherent Lifetime** | **Medium → Mitigated** | All network I/O and disk writes run on a detached worker thread. Publish immutable `ModNewsSnapshot` via mutex + atomic `gModDirty`; swap `gPendingSnapshot → gActiveSnapshot` (keeping `gPrevSnapshot` alive one cycle) strictly on the UI thread inside `InboxFacet::update()`. |
| **Minecraft Version Updates** | **Medium → Mitigated** | Function addresses move every build, and struct sizes (`0x340`, `0x88`, `0xd8`, `0x68`) or `InboxManager + 0x80` can shift across minor updates. Use string-anchored discovery for functions + verify `CoherentBind` property offsets (`title`, `content`, `inboxCategory`, `read`, `images`, `buttons`, `categoryName`, `imageUrl`) at startup by inspecting the immediate offset stores in `0x9798240`/`0x9798aa8` (or gate on game version string). If any check fails, fail-closed (skip hooking, log warning) — never crash the game. |
| **Offline / Signed-Out / MessagingService Failure** | **Low → Mitigated** | If `PlayerMessagingService` fails (`mgr + 0x213 == 1`), `InboxRoute` hides the sidebar and shows an error screen. Clearing `*(uint8_t*)(mgr + 0x213) = 0` inside `InboxFacet::update()` whenever `gActiveModCategories` is non-empty guarantees mod news remains readable offline or without Xbox sign-in. |
| **Multi-Mod Coexistence** | **Medium → Mitigated by design** | If BE-Matica and another Mayer mod both embed `modnews`, installing duplicate hooks on `InboxFacet` would duplicate/drop categories. Solve cleanly via a single process-wide C ABI registry symbol (or shared `libmodnews.so` / `dlsym(RTLD_DEFAULT, "modnews_get_host_v1")`): the first loaded mod installs the hooks and exports the host pointer; subsequent mods register their categories/feeds into the same host. |
| **External URL / Feed Security** | **Low → Mitigated** | Validate `news.json` strictly: enforce `https://` scheme for feed, image downloads, and button `link`s (reject `file://`, `javascript:`, arbitrary intents), cap JSON size (e.g. 256 KiB), cap image file size (e.g. 2 MiB, verify PNG/JPEG/GIF/WebP magic bytes), cap cached disk usage (LRU ≤ 10 MiB), and use short connect/read timeouts (5 s) so slow networks never stall shutdown. |

---

## 5. Plan & Estimate for Shared `modnews` Library

### 5.1 Feed Schema (`https://projects.1mayer.com/news.json`)

One static JSON file on `projects.1mayer.com` can serve BE-Matica and all future mods (each mod filters by `category` or subscribes to its own feed URL):

```json
{
  "schema": 1,
  "categories": [
    {
      "id": "bematica_news",
      "name": "BE-Matica News",
      "iconUrl": "https://projects.1mayer.com/news/icons/bematica.png",
      "priority": 0
    }
  ],
  "messages": [
    {
      "id": "bematica-v1.5.0",
      "category": "bematica_news",
      "template": "ImageThumbnailCTA",
      "title": "BE-Matica 1.5.0 Released",
      "sender": "Mayer",
      "date": 1797465600,
      "dateLabel": "Dec 17, 2026",
      "body": "What's new:\n- Faster schematic verification\n- Native Ore UI panel polish\n- Bug fixes for 1.26.70",
      "bannerUrl": "https://projects.1mayer.com/news/banners/bematica-1.5.0.png",
      "thumbUrl": "https://projects.1mayer.com/news/thumbs/bematica-1.5.0.png",
      "minVersion": "1.0.0",
      "maxVersion": "1.4.99",
      "buttons": [
        {
          "id": "download",
          "text": "Download Update",
          "url": "https://projects.1mayer.com/bematica",
          "action": "external"
        }
      ]
    }
  ]
}
```
*(Optional `minVersion`/`maxVersion` lets update notices target only outdated installs while release notes reach everyone.)*

### 5.2 Tiny Public C++ API (`modnews/modnews.hpp`)

```cpp
namespace modnews {
struct CategorySpec {
    std::string id;               // e.g. "bematica_news"
    std::string displayName;      // e.g. "BE-Matica News"
    std::string fallbackIconPath; // bundled local PNG written on first run
    int priority = 0;             // lower appears higher in sidebar
};

struct FeedConfig {
    std::string feedUrl;          // "https://projects.1mayer.com/news.json"
    std::string cacheDir;         // "<mod_dir>/news-cache"
    std::string modVersion;       // for optional version filtering
    uint32_t refreshCooldownSec = 3600;
};

// Idempotent; discovers existing process-wide host via dlsym or installs hooks once.
bool init(const FeedConfig& cfg);
void registerCategory(const CategorySpec& cat);
void addLocalMessage(...); // optional offline/built-in welcome or error notice
}
```

### 5.3 Architecture & File Layout (~550–700 LOC total)

Keep as a standalone CMake library (`vendor/modnews` or separate repo included as a git submodule across mods, zero extra third-party deps beyond `nlohmann/json` already fetched by PreLoader):

1. **`modnews_abi.hpp` (~120 LOC):** Exact byte-aligned `ModInboxCategory` (`0x88`), `ModInboxMessage` (`0x340`), `ModMessageImage` (`0xd8`), `ModMessageButton` (`0x68`) definitions matching `libc++` SSO layout + `static_assert(sizeof(...) == ...)` and `offsetof(...)` checks.
2. **`modnews_hooks.cpp` (~220 LOC):**
   - String-anchored runtime resolver for `InboxFacet::CoherentBind`, `BindInboxMessages`, `BindCategoryData`, `InboxFacet::update`, `setNotificationRead`, `markAllRead`, `deleteNotification`, `deleteAllRead`.
   - Virtualized array callbacks (`readElem`, `updateElem`, `getLength`, `getElemPtr`) + `ResourceRegistry::registerFile` wrapper with `libMallocRedirect.so` `free` cleanup.
   - Process-wide host singleton (`__attribute__((visibility("default"))) extern "C" ModNewsHost* modnews_get_host_v1()`) so multiple mods share one hook instance cleanly.
3. **`modnews_http_android.cpp` (~130 LOC):**
   - Uses Android's built-in `java.net.HttpURLConnection` via JNI (`JavaVM*` obtained from `JNI_OnLoad` / PreLoader) — gives full TLS 1.3, system CA certificates, HTTP redirects, and `If-None-Match` / `ETag` support with **0 KB binary bloat** (no libcurl/OpenSSL).
   - Background worker thread fetches `news.json` (respecting 1 h cooldown + cached JSON fallback when offline), validates URLs & image magic bytes, saves images to `cacheDir/<hash>.png`.
4. **`modnews_store.cpp` (~130 LOC):**
   - Parses `news.json` with `nlohmann/json`, filters by `modVersion`, merges persisted `readIds` & `dismissedIds` from `cacheDir/state.json`, computes per-category `unreadMessages`, builds immutable double-buffered snapshot, and flips `gModDirty`.

### 5.4 Implementation & Verification Estimate

| Phase | Scope | Estimate |
|---|---|---:|
| **Phase 1: Core Hook Spike** | `modnews_abi.hpp` + `modnews_hooks.cpp` with 1 hardcoded local category + 1 hardcoded message (bundled PNG icon + banner + external link button) verified on phone | **0.5 – 1 day** |
| **Phase 2: Feed, Images & Persistence** | `modnews_http_android.cpp` (JNI HTTPS + image cache) + `modnews_store.cpp` (`news.json` parser, `state.json` read/dismiss persistence, offline fallback) | **0.5 – 1 day** |
| **Phase 3: Multi-Mod Host & Hardening** | `modnews_get_host_v1` multi-mod singleton, `markAllRead`/`deleteNotification` hooks, startup offset sanity-check (fail-closed on version drift), host unit tests for JSON/state/filter logic | **0.5 day** |
| **Total** | Production-ready shared library integrated into BE-Matica + `projects.1mayer.com/news.json` live | **~1.5 – 2.5 days** |

**Device verification checklist (when implemented):**
1. Main Menu bell shows unread count badge for unread BE-Matica News items.
2. Opening Inbox shows **"BE-Matica News"** with custom PNG icon and unread pill; clicking shows Recent/History list.
3. Opening a message renders the 16:9 banner image, title, sender, date, multiline body, and primary CTA button; opening marks it read (badge decrements immediately and persists across game restarts).
4. Tapping the CTA button opens `https://projects.1mayer.com/...` in Android browser without crash or network errors in `logcat`.
5. Airplane mode / signed-out account still displays cached news and icons without triggering the Inbox error screen.
6. Built-in Mojang categories (`News`, `Realms`, `Invites`, `Feedback`) continue to display, mark read, and delete normally.
