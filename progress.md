# Minecraft Bedrock 1.26.70.3 arm64 port

## 2026-12-10

Read the porting playbook, existing ABI notes and tooling guidance. Both ELF inputs and the offline vendor tree are present. Comparing signatures and virtual tables before changing runtime discovery. Device testing belongs to the lead.

Matched ClientLevel and ServerLevel slot 0xA80 to 0xFC381EC and the concrete ServerPlayer tick slot to 0xECDBE48. The two old dispenser/dropper slot-0x280 references both lead to 0x102536E0 in the new tables. The competing candidate has only one reference. Both mapped TextureVariantWrap call sites (0xA0ECF10, 0xA0708DC) call 0xA066520. Checking constructor and renderer field layouts.
