# Research spike (NO product code): put our own news in Minecraft's built-in Inbox
Owner saw another Android client ("NexCaise News") add its own category + message (title, sender, date, banner image, body)
to the game's Inbox screen (main menu > inbox: categories NexCaise News / News / Realms / Invites / Marketplace Pass / Feedback,
Details page with image + text). We want the same for "BE-Matica News" (release notes, update links) and maybe our other mods.
Clean-room: study ONLY the game (1.26.70.3) and public docs. Never download, decompile or copy that other client.
Decompile: /run/media/mayer/Primary/DevTools/ghidra-q70/q 'sym X' | 'decomp A' | 'xrefs A' | 'callers A' | 'asm A N' | 'name A NAME'
(fully analysed; no string search command: find strings by reading the .so with python/`strings -t x` on
"Personal Projects/levi-litematica/re/mcpe-1.26.70.3/libminecraftpe.so" then add 0x100000 for Ghidra and use xrefs). Don't stop the server.
Find with addresses + evidence:
1. Which UI system renders the Inbox (Ore UI/Gameface facet vs JSON UI) and the data path: the service/manager that holds inbox
   categories and messages (where they come from: Xbox/PlayFab messaging, cached JSON on disk?), their C++ structs (title, body,
   sender, date, image URL/texture, category, read state, actions/buttons).
2. The smallest client-side hook to (a) add a category with our own icon, (b) add messages with image + text, (c) mark read state,
   (d) a button/link action (open URL). Prefer appending to the list the UI reads (getter/facet provider) over faking network data.
   Any on-disk cache file a mod could write instead of hooking? (check the game's data dirs/file names referenced near the messaging code).
3. Where images can come from (local file in our mod folder vs URL) and how the game loads them for this screen.
4. Risks: servers/anti-cheat (should be none, it's menu-only), versions, crash safety.
5. Plan + estimate for a tiny shared "mod news" library our mods can use (feed from projects.1mayer.com/news.json).
Write docs/INBOX-RESEARCH.md, commit only that doc. No builds. Do not push, merge, post or send anything.
