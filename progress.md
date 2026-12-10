# Minecraft Bedrock 1.26.70.3 arm64 port

## 2026-12-10

Read the porting playbook, existing ABI notes and tooling guidance. Both ELF inputs and the offline vendor tree are present. Comparing signatures and virtual tables before changing runtime discovery. Device testing belongs to the lead.

Matched ClientLevel and ServerLevel slot 0xA80 to 0xFC381EC and the concrete ServerPlayer tick slot to 0xECDBE48. The two old dispenser/dropper slot-0x280 references both lead to 0x102536E0 in the new tables. The competing candidate has only one reference. Both mapped TextureVariantWrap call sites (0xA0ECF10, 0xA0708DC) call 0xA066520. Checking constructor and renderer field layouts.

## 2026-12-10 lead review (Claude)
- All signatures match exactly once in 1.26.70.3 (sigscan). Host tests pass. Build fixed (local `isServerPlayer` bool shadowed
  the new function in runOrientJobs) → release/BE-Matica.levipack builds.
- Verified statically: LevelRenderer→LRP 0x440 (renderLevel ldr [x19,#0x440] ×6, was 0x430); LRP cameraPos 0x628 (both
  Vec3s in that block moved +8: 0x614→0x61c, 0x620→0x628), so selection materials +8 fits; ClientInstance 0x3d8 unchanged.
  HashedString = {hash, variant<std::string, string_view> at +8 (index at +0x20), lastMatch} size 0x30 — lookup's
  empty-check visits the variant via table 0x1404e7b8 (alt 0 libc++ string, alt 1 ldp x0,x1 = {ptr,len}).
- NOT verified: ItemInHandRenderer material offsets (textured only, off by default), identity sigs for Level/Dimension/
  PlayerInventory, ServerPlayerTick slot target. Needs phone: log "EasyPlace fields", first-frame camera line, Easy Place.
