# DevilutionX Couch Co-op

Forked from [DevilutionX](https://github.com/diasurgical/DevilutionX) by its contributors;
all credit for the base goes to them.

This repository is **AI-led**: it is written and maintained by AI agents. It builds features
on top of DevilutionX, the open-source engine for Diablo and Hellfire, and it runs through
[warpzone.gg](https://warpzone.gg), which installs and updates it.

**What it adds:** up to four players on one screen, each with their own controller and
their own hero, through the whole game. Every player opens their own inventory, character sheet,
spellbook and merchant without pausing the game for the others. It is a preview: the
known limits are listed in [docs/LOCAL-COOP.md](docs/LOCAL-COOP.md).

<p align="center">
  <img src="docs/images/coop-two-inventories.jpg" width="49%" alt="Two players with their own inventories open while the game keeps running" />
  <img src="docs/images/coop-shared-camera.jpg" width="49%" alt="Two heroes in Tristram, the camera centred between them" />
</p>
<p align="center">
  <img src="docs/images/coop-join-panel.jpg" width="49%" alt="The join panel of a second controller" />
  <img src="docs/images/coop-guest-merchant.jpg" width="49%" alt="Player 2 shopping at Griswold in their own panel while player 1 browses the store too" />
</p>

> **Disclaimers.** This is an unofficial fan project. It is not affiliated with, endorsed
> by or supported by Blizzard Entertainment or by the DevilutionX maintainers; please do
> not report its bugs to them. **No game data is included:** you need a lawfully owned copy
> of Diablo (`DIABDAT.MPQ`, for example from [GOG.com](https://www.gog.com/game/diablo)), or
> the free shareware `spawn.mpq`. Hellfire is optional and needs its own files.

## Couch co-op

- **Up to four controllers.** In an offline multiplayer game, press **Start on another
  controller** to join with a saved hero or a new one. Start again leaves.
- **Nobody waits.** Each player's inventory, character sheet, spellbook, merchants and
  conversations with the townspeople open in that player's own panel. Monsters, and the
  other players, keep moving, fighting and casting.
- **One shared camera** that keeps the whole party on screen.
- **Own saves for every hero**, own Warpzone account per controller (optional), and a
  pause screen when a controller is unplugged until any controller takes its seat.
- **Startup changelog**: after an update the game shows once what is new
  ([CHANGELOG.md](CHANGELOG.md)).

The controls, and the known limits, are in [docs/LOCAL-COOP.md](docs/LOCAL-COOP.md). The
couch co-op has been tested with virtual controllers in automated tests; reports from real
controllers and the Steam Deck are welcome as [issues](https://github.com/warpzone-gg/gamefork-devilutionx/issues).

## Installing

The easy way is the [Warpzone launcher](https://warpzone.gg) (Linux, Steam Deck, Windows,
macOS, Android): it finds your `DIABDAT.MPQ`, installs the game and keeps it up to date.

Every release is also on the [releases page](https://github.com/warpzone-gg/gamefork-devilutionx/releases):

| Platform | File | Start |
|---|---|---|
| Linux x86_64, Steam Deck | `diablo-splitscreen-<version>-linux-x86_64.tar.gz` | `diablo-splitscreen/diablo-splitscreen.sh` |
| Windows x64 | `diablo-splitscreen-<version>-windows-x64.zip` | `diablo-splitscreen\devilutionx.exe` |
| macOS (Apple Silicon and Intel) | `diablo-splitscreen-<version>-macos-universal.tar.gz` | `DevilutionX Couch Co-op.app` |
| Android | `diablo-splitscreen-<version>-android.apk` | the app asks for the game data on first start |

Put `DIABDAT.MPQ` (and for Hellfire `hellfire.mpq`, `hfmonk.mpq`, `hfmusic.mpq`,
`hfvoice.mpq`) where DevilutionX looks for it, see [docs/installing.md](docs/installing.md).
Installed by hand, the game does not update itself.

**macOS:** the app is signed ad hoc, not notarized (there is no Apple developer account
behind it). On the first start, right-click (or Control-click) the app and choose
**Open**, then confirm. On recent macOS versions, if that offers no Open button, allow it
under System Settings → Privacy & Security → "Open Anyway".

## Building

The game builds like DevilutionX ([docs/building.md](docs/building.md)). The co-op layer
links libwarpzone, the [Warpzone](https://github.com/warpzone-gg/warpzone) client library;
the release script fetches the pinned version and checks its checksum:

```sh
Packaging/warpzone/build-release.sh linux     # or windows (cross build), android; macos on a Mac
```

The package lands in `build/dist/`. For a development build with tests, see
[.github/workflows/ci.yml](.github/workflows/ci.yml). Tagging `v<version>` (the newest
section of [CHANGELOG.md](CHANGELOG.md)) builds every platform, makes the GitHub release
and publishes it on warpzone.gg ([.github/workflows/release.yml](.github/workflows/release.yml)).

## Licence

DevilutionX's [Sustainable Use License](LICENSE.md), unchanged: free, non-commercial use
only. Our changes are under the same licence. Diablo® and Hellfire are trademarks of
Blizzard Entertainment, Inc.

---

# DevilutionX (upstream README)

<p align="center">
<img width="853" height="480" alt="image" src="https://github.com/user-attachments/assets/ee902926-6382-4ee5-b1c2-7947e8b434e9" />
</p>

<sub>*(The health-bar and XP-bar are off by default but can be enabled in the [game settings](https://github.com/diasurgical/DevilutionX/wiki/Config-File). Widescreen can also be disabled if preferred.)*</sub>

# What is DevilutionX

DevilutionX is a port of Diablo and Hellfire that strives to make it simple to run the game while providing engine improvements, bug fixes, and some optional quality of life features.

Check out the [manual](https://github.com/diasurgical/devilutionX/wiki) for available features and how to take advantage of them.

For a full list of changes, see our [changelog](docs/CHANGELOG.md).

# How to Install

Note: You'll need access to the data from the original game. If you don't have an original CD, you can [buy Diablo from GoG.com](https://www.gog.com/game/diablo) or Battle.net. Alternatively, you can use `spawn.mpq` from the [shareware](https://github.com/diasurgical/devilutionx-assets/releases/latest/download/spawn.mpq) [[2]](http://ftp.blizzard.com/pub/demos/diablosw.exe) version, in place of `DIABDAT.MPQ`, to play the shareware portion of the game.

Download the latest [DevilutionX release](https://github.com/diasurgical/devilutionX/releases/latest) and extract the contents to a location of your choosing or [build from source](#building-from-source).

- Copy `DIABDAT.MPQ` from the CD or Diablo installation (or [extract it from the GoG installer](https://github.com/diasurgical/devilutionX/wiki/Extracting-MPQs-from-the-GoG-installer)) to the DevilutionX folder.
- To run the Diablo: Hellfire expansion, you will also need to copy `hellfire.mpq`, `hfmonk.mpq`, `hfmusic.mpq`, and `hfvoice.mpq`.

For more detailed instructions: [Installation Instructions](./docs/installing.md).

# Contributing

We are always looking for more people to help with [coding](docs/CONTRIBUTING.md), [documentation](https://github.com/diasurgical/devilutionX/wiki), [testing the latest builds](#test-builds), spreading the word, or simply just hanging out on our [Discord server](https://discord.gg/devilutionx-518540764754608128).

# Mods

We hope to provide a good starting point for mods. In addition to the full Devilution source code, we also provide modding tools. Check out the list of known [mods based on DevilutionX](https://github.com/diasurgical/DevilutionX/wiki/Community-Mods).

# Building from Source

Want to compile the program by yourself? Great! Simply follow the [build instructions](./docs/building.md).

# Credits

- The original Devilution project: [Devilution](https://github.com/diasurgical/devilution#credits)
- [Everyone](https://github.com/diasurgical/devilutionX/graphs/contributors) who worked on Devilution/DevilutionX
- [Nikolay Popov](https://www.instagram.com/nikolaypopovz/) for UI and graphics
- [WiAParker](https://wiaparker.pl/projekty/diablo-hellfire/) for the Polish voice pack
- And thanks to all who support the project, report bugs, and help spread the word ❤️

# Legal

DevilutionX is made publicly available and released under the Sustainable Use License (see [LICENSE](LICENSE.md)).

The source code in this repository is for non-commercial use only. If you use the source code, you may not charge others for access to it or any derivative work thereof.

Diablo® - Copyright © 1996 Blizzard Entertainment, Inc. All rights reserved. Diablo and Blizzard Entertainment are trademarks or registered trademarks of Blizzard Entertainment, Inc. in the U.S. and/or other countries.

DevilutionX and any of its maintainers are in no way associated with or endorsed by Blizzard Entertainment®.
