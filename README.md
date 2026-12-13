# Arcanum Remaster

> [!NOTE]
> **Version 1.0.0** is the first release. The remaster is a long-term project and is still being developed: more changes are on the way, and some may still change.

A remaster of *Arcanum: Of Steamworks and Magick Obscura* built on Arcanum Community Edition (below): quality-of-life improvements and better graphics that keep the original feel, with saves that stay compatible with the original game in both directions.

It also restores cut content. The six extra modules (Vormantown, Dusty Dunes, Time, Hellgate, Buried Secrets and Lost Dungeon of Souls) become side areas of the single-player game, with their quests, characters and maps, and some lines the game had but never used can be reached again.

See [REMASTER.md](REMASTER.md) for every change.

You must own Arcanum to play. This repository and the releases contain no game data: the restored content is built on your computer from your own game files.

## Installing the remaster (Windows)

1. Download `ArcanumRemaster-1.0.0-Setup.exe` from [Releases](https://github.com/iLLmaticus47/arcanum-remaster/releases).
2. Run it. It finds your Arcanum folder (Steam or GOG). If it does not, pick the folder that holds `arcanum1.dat` and `modules`.
3. Choose what you want:
   - **Arcanum Remaster** (always installed): the game with its fixes, sharper picture, interface scaling and camera zoom.
   - **Restored content**: the six modules in the single-player game. Setup builds it from your own module archives, which takes a few minutes.
   - **Item rarity**: common, rare, epic, legendary and divine items (divine weapons and armor never break).
   - **Quest item markers** in the inventory.
4. Pick the interface size and game options. They are kept in `remaster.ini` next to the game, where you can change them later.
5. Start the game with `arcanum-ce.exe` or the desktop shortcut. The original `Arcanum.exe` is left as it is.

Setup changes no original game file, and the uninstaller takes away what it added. Saves stay compatible with the original game. For a save to work in both versions, make it in an area that exists in both. A save made inside a restored module (Vormantown, Dusty Dunes and the others) loads only where the restored modules are installed.

If you would rather install by hand, `ArcanumRemaster-1.0.0-win32.zip` has the game and the data lists. Copy them into your Arcanum folder. The restored content is then built with `remaster/tools/modules/Build-ModulesMod.ps1`.

---
# Arcanum Community Edition

> [!IMPORTANT]
> This is a beta, technology preview, or whatever other label you have in mind for a pre-release software.

## Status

The game is ready, but I haven't tested everything - just the speedrun - and that was about three months ago, so things might have changed since then.

Regarding the source code, about half of the modules (not half of the code) are in good shape. All APIs have meaningful names, along with brief documentation, annotations, and explanations (see `skill.c` and `quest.c` as examples). The other half may have cryptic names, little to no symbols , and no documentation at all (`anim.c` is extremely large and hard to understand).

## Installation

You must own the game to play. Purchase your copy on [GOG](https://www.gog.com/game/arcanum_of_steamworks_and_magick_obscura) or [Steam](https://store.steampowered.com/app/500810).

<details>
    <summary>Minimum installation</summary>

    ```
    .
    ├── arcanum1.dat
    ├── arcanum2.dat
    ├── arcanum3.dat
    ├── arcanum4.dat
    ├── modules
    │   ├── Arcanum
    │   │   ├── movies
    │   │   │   ├── 00069.bik
    │   │   │   ├── 01138.bik
    │   │   │   ├── 02112.bik
    │   │   │   ├── 50000.bik
    │   │   │   ├── 51169.bik
    │   │   │   ├── 91568.bik
    │   │   │   ├── A0021.bik
    │   │   │   ├── G0021.bik
    │   │   │   └── movies.mes
    │   │   └── sound
    │   │       └── music
    │   │           ├── Arcanum.mp3
    │   │           ├── Caladon.mp3
    │   │           ├── Caladon_Catacombs.mp3
    │   │           ├── Cities.mp3
    │   │           ├── Combat 1.mp3
    │   │           ├── Combat 2.mp3
    │   │           ├── Combat 3.mp3
    │   │           ├── Combat 4.mp3
    │   │           ├── Combat 5.mp3
    │   │           ├── Combat 6.mp3
    │   │           ├── CombatMusic.mp3
    │   │           ├── Dungeons.mp3
    │   │           ├── DwarvenMusic.mp3
    │   │           ├── Interlude.mp3
    │   │           ├── Isle_of_Despair.mp3
    │   │           ├── Kerghan.mp3
    │   │           ├── Mines.mp3
    │   │           ├── Qintara.mp3
    │   │           ├── Tarant.mp3
    │   │           ├── Tarant_Sewers.mp3
    │   │           ├── Towns.mp3
    │   │           ├── Tulla.mp3
    │   │           ├── Vendegoth.mp3
    │   │           ├── Villages.mp3
    │   │           ├── Void.mp3
    │   │           └── Wilderness.mp3
    │   ├── Arcanum.PATCH0
    │   ├── Arcanum.dat
    │   └── Vormantown.dat
    └── tig.dat
    ```
</details>

### Windows

Download and copy `arcanum-ce.exe` to your `Arcanum` folder. It serves as a drop-in replacement for `arcanum.exe`.

### Linux

- Use the Windows installation as a base - it contains the data assets needed to play. Copy the `Arcanum` folder somewhere, for example `/home/john/Desktop/Arcanum`.

- Alternatively, you can extract the required files from the GOG installer:

```console
$ sudo apt install innoextract
$ innoextract ~/Downloads/setup_arcanum.exe -I app
$ mv app Arcanum
```

- Download and copy `arcanum-ce` to this folder.

- Run `./arcanum-ce`.

### macOS

> [!NOTE]
> macOS 10.13 (High Sierra) or higher is required. Runs natively on Intel-based Macs and Apple Silicon.

- Use the Windows installation as a base - it contains the data assets needed to play. Copy the `Arcanum` folder somewhere, for example `/Applications/Arcanum`.

- Alternatively, if you have Homebrew installed, you can extract the required files from the GOG installer:

```console
$ brew install innoextract
$ innoextract ~/Downloads/setup_arcanum.exe -I app
$ mv app /Applications/Arcanum
```

- Download and copy `Arcanum Community Edition.app` to this folder.

- Run `Arcanum Community Edition.app`.

### Android & iOS

These ports are not currently intended for players. Touch controls are not yet implemented, and window management is subpar. No further instructions will be provided until these issues are resolved (but you can easily figure it out, it's not rocket science).

## Building from source

Check [`ci-build.yml`](.github/workflows/ci-build.yml) for details on how the project is compiled.

## Configuration

Several configuration options are available as command-line switches (admittedly not very user-friendly):

- `-4637`: Enable cheat level 3

- `-window`: Run in windowed mode (default is fullscreen)

- `-geometry=1280x720`: Set window size (default is 800x600)

When `HighRes/config.ini` from the Unofficial Arcanum Patch is present in the game directory, Community Edition also imports `Width`, `Height`, `Windowed`, `ShowFPS`, `ScrollFPS`, `ScrollDist`, `Logos`, and `Intro` at startup.

## Contributing

Play the game and file bugs if any (there are likely many). Attach a save game for investigation. Suggestions for quality of life improvements are also welcome. The major objective for 25H2 is to clarify remaining functions.

## License

The source code is this repository is available under the [Sustainable Use License](LICENSE.md).
