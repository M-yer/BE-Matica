# BE-Matica

An open-source, Litematica-style schematic mod for **Minecraft Bedrock Edition on Android**, loaded by [LeviLaunchroid](https://github.com/LiteLDev/LeviLaunchroid).

Load a saved build, see it as a ghost preview in your world, and build it block by block.

BE-Matica is based on [Structura](https://github.com/Zxwmwmwm/Structura) by ZXW. Its textured hologram and map art draw on [LHolo](https://github.com/MarmieQi/LHolo) by MarmieQi (see [Credits](#credits)).

> **Status: early but usable.** Preview, layers, material list and Easy Place work on a test device; expect rough edges.

## Roadmap

- [x] Mod skeleton that loads in LeviLaunchroid
- [x] Read `.mcstructure` files (Bedrock structure block exports)
- [x] Ghost preview of the structure in the world
- [x] Move, rotate and mirror the preview
- [x] Layer view (show one Y level at a time)
- [x] Material list: what blocks you need, with a tick-off list on screen
- [ ] Highlight missing and wrong blocks
- [x] **Easy Place**: tap a ghost block to place the correct block, including in mid-air (Air build)
- [ ] Easy Place: matching rotation/state, not just the block
- [x] Java `.litematic` import: converted to `.mcstructure` (blocks only; chest contents and entities are not carried over)
- [ ] Other Java formats: `.schem`, `.schematic`, `.nbt`

## Install

1. Install [LeviLaunchroid](https://github.com/LiteLDev/LeviLaunchroid/releases) and the official Google Play Minecraft.
2. Download `BE-Matica.levipack` from [Releases](../../releases).
3. Import it in LeviLaunchroid's mod manager and enable it.

Only arm64 (64-bit ARM) Android devices are supported.

## Building

See [CONTRIBUTING.md](CONTRIBUTING.md#building).

## Contributing

Contributions are welcome. Please read [CONTRIBUTING.md](CONTRIBUTING.md) first, especially the **clean-room rule**.

## Credits

- [Structura](https://github.com/Zxwmwmwm/Structura) by ZXW ([Zxwmwmwm](https://github.com/Zxwmwmwm)): BE-Matica is based on Structura; no Structura code is included.
- [LHolo](https://github.com/MarmieQi/LHolo) by [MarmieQi](https://github.com/MarmieQi) (GPL-3.0):
  - **Textured hologram:** how to keep the section meshes and position them with the game's world matrix was learned by studying LHolo's Android build. LHolo was also studied for how placed blocks are rendered.
  - **Map art:** the map art generator was inspired by LHolo's.
- [LeviDDUI](vendor/leviddui) (MIT, see its [licence](vendor/leviddui/LICENSE)): the runtime behind the Ore UI menu.
- Panel icons from [Lucide](https://lucide.dev) (ISC licence, © Lucide Icons and Contributors), drawn with [lunasvg](https://github.com/sammycage/lunasvg) (MIT).
- Java → Bedrock block table: [PrismarineJS/minecraft-data](https://github.com/PrismarineJS/minecraft-data) (MIT), see [data/README.md](data/README.md).
- Sample `.litematic` test files: [schematic4j](https://github.com/SandroHc/schematic4j) (MIT), see [tests/data/litematic](tests/data/litematic).

### An apology to MarmieQi

LHolo should have been credited here from the start, and it wasn't. The credit in the code was also removed in December, and the `LICENSE` file in this repository was a copy of LHolo's with MarmieQi's name still in it. That was my responsibility. The credit is back, and the licence file is now the standard GPL-3.0 text. I'm sorry, MarmieQi.

## Ore UI menu

Install the [LeviDDUI](vendor/leviddui) mod next to BE-Matica and the settings show an **Open Ore UI menu** button: the same menu as a native Minecraft screen. Without LeviDDUI, BE-Matica works as before.

## License

[GPL-3.0](LICENSE): you may use, change and share BE-Matica, but any mod or build that includes its code must also be released under GPL-3.0 with full source and credit. Releases up to v0.1.3-beta.4 were MIT. `vendor/leviddui/LeviDDUI.h` is from the LeviDDUI SDK (MIT, see vendor/leviddui/LICENSE). Not affiliated with Mojang, Microsoft, LiteLDev or the Litematica authors.
