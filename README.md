# Dirt Town - Advanced Settings

Adds an **ADVANCED** section at the end of the game's **Settings window**, in the game's own style: more control over the graphics
and over what the simulation spends time on.

![the mod's preview image](assets/preview.webp)

> **Also a showcase.** Besides being useful on its own, this mod shows how to build a section with the game's own widgets inside the Settings window through [Mod Settings](https://github.com/my-name-is-samael/dirttown-mod-settings) (`MS_RegisterSection`, `MS_Tr`): read `advanced_settings.c` if you write a mod.

## Features
| Option | What it does |
|---|---|
| Shadows | Off, ambient occlusion only, or on |
| Shadow distance | How far around you shadows are drawn |
| Grass density | Off / Low / Normal / High / Max (High and Max add more small grass) |
| Vegetation distance | How far grass, plants and flowers are drawn (0% grows none) |
| Tree detail distance | How far trees keep their full detail |
| Render distance | Nothing is drawn past it: 50 m to 1000 m, or Unlimited. Fog hides the edge while it is on |
| Fog | The distance haze, thicker with a short render distance |
| Ground details | The small shards on moved ground and piles |
| Machine detail distance | How far away machines keep their detailed model |
| Outlines | The inked outline around shapes (the white selection outline stays) |
| Clear weather | Holds the weather clear, no rain and no snow (a game of your own only) |
| Low End Mode | Frames stop waiting for the display's refresh and are held to 60 a second (can tear) |
| Quick terrain formation | Moved dirt and gravel come to rest and merge into the ground 16 times sooner |
| Quick rocks formation | Rocks and pieces of rock are put to rest 4 times sooner and from a higher speed |

The distance sliders show a percentage where 50% is the game's own value.

## Requirements
- **[Dirt Town Mod Loader](https://www.nexusmods.com/dirttown/mods/87)** (loader 4.1.1 or newer) on Dirt Town v0.2.0 (game id `8bc760ee0dcf`).
- **[Mod Settings](https://github.com/my-name-is-samael/dirttown-mod-settings)** (required): it adds the section to the Settings window. Without it there is no ADVANCED section and every option stays at the game's own behaviour.

## Installation
1. Install the [Dirt Town Mod Loader](https://www.nexusmods.com/dirttown/mods/87) and check that the game starts with it.
2. Install [Mod Settings](https://github.com/my-name-is-samael/dirttown-mod-settings) (`<Dirt Town>/mods/mod_settings`).
3. Copy this folder (`advanced_settings`, with its `mod.toml`, DLL and `lang` folder; the `src` folder is only needed to build) into `<Dirt Town>/mods/`.
4. Start the game. `mods/modloader.log` says what the mod did (its lines start with ` advanced_settings:`).

## Configuration
Everything is in the Settings window. The values are stored in `<Dirt Town>/mod_configs/advanced_settings.ini` (one line per option,
with its meaning in `mod.toml`), read again while the game runs.

## Limits
- Most options write the game's **look table** and **site settings** in memory. The mod checks that the values it finds are in the
  expected range; an option whose data is not what the mod expects **switches itself off**, and the row says "Not available" (the log tells why).
- Some options only apply once a game (a site) is loaded.
- Clear weather works on a game of your own only, not when you join someone else's.
- Low End Mode asks the graphics API for another present mode; if the driver refuses it, the log says so and the mode stays off.
- The render distance changes the camera's far plane: nothing beyond it is drawn.
- Quick terrain/rocks formation change how the simulation settles: big piles may end steeper.

## Compatibility
The mod hooks the game at fixed addresses found in **one build** of Dirt Town (game id `8bc760ee0dcf`, v0.2.0). On another build it
switches itself off and says why in `mods/modloader.log` instead of hooking the wrong code. After a game update it may need to be checked again.

## Languages
The texts are in `lang/en.txt` (the source) and `lang/fr.txt`, as lines `key = text`. The language is the game's own setting; a text
missing from a language is shown in English. To add a language, copy `en.txt` to `<language>.txt` (`de.txt`, `es.txt`...) and
translate what is after each `=`; pull requests are welcome.

## Troubleshooting
- No ADVANCED section: check `mods/modloader.log` for `advanced_settings:` lines (`ADVANCED section registered with Mod Settings`). `Mod Settings is required and was not found` means `mods/mod_settings` is missing or did not load.
- An option says "Not available": the game data is not what the mod expects (a game update); the log has the `OUT OF RANGE` line.

## Uninstall
Delete the folder from `<Dirt Town>/mods/`. The settings files in `<Dirt Town>/mod_configs/` can stay or go; nothing is written to the game's own files.

## Building from source
This repository is meant to live as the `src` folder of the mod's own folder (`<Dirt Town>/mods/advanced_settings/src`), but it builds anywhere.

1. Install Visual Studio with the C++ desktop tools (MSVC, x86-64).
2. Copy **`modloader.h`** from the Dirt Town Mod Loader SDK (`sdk/modloader.h` in the loader's package) to `include/modloader.h`:
   the file belongs to the loader and is not part of this repository.
3. Run `build.bat` (the result is in `dist/advanced_settings/`: the DLL, `mod.toml` and `lang/`), or `build.bat deploy` to put it straight in the
   parent folder. If Visual Studio is not in its default place, set the `VCVARS` environment variable to your `vcvars64.bat` first.

Layout: `advanced_settings.c` (the mod), `include/` (headers of the libraries it talks to), `lang/` (texts), `mod.toml` (the loader's manifest).

## Credits
Most of these settings are **inspired by [Useful Functions](https://www.nexusmods.com/dirttown/mods/174)** (Nexus Mods). This mod is an independent implementation made to run on the Dirt Town Mod Loader and to sit in the game's Settings window through Mod Settings.

## AI disclosure
This mod was written with the help of an AI assistant (Anthropic's Claude, through Claude Code): the code, the documentation and the translations were drafted by the AI, from my requests, game analysis and feedback. I reviewed and tested the result in the game, but it may still contain mistakes: please report any problem you find.

## License
GPL-3.0, see [LICENSE](LICENSE).

## Support
If you enjoy this mod, you can support my work by buying me a coffee. It is never expected, and the mod stays free either way. Thank you!

<p align="center">
  <a href="https://buymeacoffee.com/TontonSamael"><img src="assets/buymeacoffee.png" alt="Buy me a coffee" width="200"></a>
</p>
