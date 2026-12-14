<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="branding/banner-dark.png">
    <img src="branding/banner.png" width="100%" alt="DSInGameMenu: the logo, a D with a pause sign, and the name">
  </picture>
</p>

An in-game menu for [Pico Loader](https://github.com/LNH-team/pico-loader) on the DSpico, with **save states** and
**cheats**. It pauses the game, so you can save the exact moment you are in, load it back later, or turn cheats on and
off without restarting.

DSInGameMenu is built on [Pico Cheat Menu](https://github.com/MattiaSt1/Pico-Cheat-Menu) by Esentasse, which provides
the way the menu gets into the game and the whole cheat menu. See [Credits](#credits) for what comes from where.

<p align="center">
  <img src="docs/screenshots/save-states.png" width="384" alt="The Save States page of the menu: four slots, two with a thumbnail of Mario Kart DS">
  <img src="docs/screenshots/cheats.png" width="384" alt="The Cheats page of the menu: a list of cheats and folders">
</p>

## Features

- **Save states** for games running in DS mode:
  - 4 slots per game, each with the date and time of the save and a thumbnail of the screen.
  - Both processors of the DS are saved: the game continues exactly where it was, with its music and sound effects.
  - Quick save and load with button combinations, in the selected slot.
  - Works in 3D games: a save waits for a moment when the 3D hardware is idle.
- **Cheats**: every cheat of the game from `usrcheat.dat`, with folders and notes, as in Pico Cheat Menu.
- **The look of Pico Launcher**: the menu, the status screen and the screens shown while saving or loading follow the
  active theme of Pico Launcher (Material Design 3 colors, light or dark) and use its Noto Sans fonts.
- No ROM is patched and Pico Loader does not need to be rebuilt.

## Controls

| Buttons                       | Action                                                       |
|-------------------------------|--------------------------------------------------------------|
| **L + R + Start**             | Open the menu (the combination can be changed, see below)    |
| **L + R + Up + Select**       | Save to the selected slot                                    |
| **L + R + Right + Select**    | Load the selected slot                                       |

The game is paused while the menu is open. **L** and **R** switch between the two pages of the menu.

### Save States page

| Button       | Action                                                                  |
|--------------|-------------------------------------------------------------------------|
| D-pad        | Select a slot (the 4 slots are cards in a 2x2 grid)                     |
| A            | Open the actions of the slot: **Load**, **Save** and **Cancel**         |
| Left / Right | Choose an action (inside the actions)                                   |
| B            | Close the actions / close the menu                                      |

Each card shows the thumbnail of its save, the date and its number, and marks the newest save. The selected slot is
also the one that the quick save and load combinations use.

<p align="center">
  <img src="docs/screenshots/slot-actions.png" width="384" alt="The actions of a slot: Load, Save and Cancel">
</p>

### Cheats page

| Button       | Action                                                                   |
|--------------|--------------------------------------------------------------------------|
| Up / Down    | Move through the list (hold to scroll)                                   |
| Left / Right | Page up / page down (hold to repeat)                                     |
| A            | Turn a cheat on or off / open a folder                                   |
| B            | Go back / close the menu                                                 |
| Select       | Show the description of the selected cheat (Select or B closes it)       |
| Start        | Turn off all cheats (only those of the open folder, when inside one)     |

The changes are applied when the menu is closed.

### While saving or loading

The bottom screen shows "Saving..." or "Loading...", then the result until the buttons are released:

<p align="center">
  <img src="docs/screenshots/saving.png" width="320" alt="The screen while saving: Saving... Do not turn off the console">
  <img src="docs/screenshots/saved.png" width="320" alt="The screen after saving: Saved, the state is in its slot">
</p>

| Screen                         | Meaning                                                                         |
|--------------------------------|---------------------------------------------------------------------------------|
| Saved / Loaded                 | Done                                                                            |
| Saved / Loaded without the sound | Done without the sound side of the game (the arm7); after loading, the music may not continue |
| Not saved                      | The game was busy drawing 3D for a whole second. Try again                      |
| Could not save / Could not load | The SD card failed, the slot is empty or from another version, or the game runs in DSi mode |

If these screens cannot be shown (for example when `_pico/ingamemenu/` cannot be written), both screens show a color
instead: blue while saving or loading, then green (done), yellow (done without the sound side) or red (failed).

## Installation

1. Download the zip of the latest release from the [Releases](../../releases) page (or [build it](#building)) and
   copy its `_pico` folder to the root of the SD card.
2. Put your own Pico Loader binaries (`picoLoader7.bin` and `picoLoader9.bin`) in `_pico/loader/`.
   The fork must support cheats passed by the launcher (API version 3).
3. Put the other Pico Loader files (`aplist.bin`, `savelist.bin`, `patchlist.bin`) and, for cheats, your
   `usrcheat.dat` in `_pico/`.

The menu creates these files on the SD card:

- `_pico/states/<name of the .nds>.rts`: the save states of each game, about 19 MB per game. It is created the first
  time the game starts.
- `_pico/cheatmenu.bin`: the menu and the game's code while the menu is open.
- `_pico/cheatmenu-hotkey.bin`: the combination of the menu, when it is changed.
- `_pico/ingamemenu/vram.bin`: the part of the game's video memory that the menu and the save and load screens
  borrow, while they are shown.
- `_pico/ingamemenu/screens.bin`: the screens shown while saving or loading, drawn with the colors of the theme. They
  are drawn again when the theme changes.

## Status screen

<p align="center">
  <img src="docs/screenshots/status-screen.png" width="256" alt="The status screen: the game, the progress, the combination of the menu, and the logo on the bottom screen">
</p>

The status screen of Pico Cheat Menu has a new look, in the style of Pico Launcher, with the same information: while a
game starts, the top screen shows the progress (the SD card, Pico Loader and the cheat menu with the number of cheats
of the game) and the combination that opens the menu. It also shows the name of the game and whether it runs in DS or
DSi mode. Hold **Down** there to change the combination that opens the menu:

1. Release all buttons, then press the buttons to include. Each press adds or removes a button.
2. Hold **Start alone for one second** to save. A short Start press adds or removes Start from the combination.
3. After saving, press **A** to continue starting the game.

To leave without saving, hold **B alone for two seconds**. Hold **B alone for five seconds** to restore the default
**L + R + Start**. Supported buttons are A, B, L, R, Start, Select and the D-pad.

To turn the menu off for all games, create an empty file named `parasite-transparent` in `_pico/`.
`_picoboot.nds`, the boot file of the DSpico, always starts without the menu.

## Limitations

- Save states only work in DS mode. In DSi mode there may not be enough room for the save states where Pico Loader
  places the resident part, so games in DSi mode get the cheat menu only, and the Save States page shows that save
  states are not available. Which mode a game runs in depends on the console:
  - **DS and DS Lite**: every game runs in DS mode, so every game should get save states (not tested yet).
  - **DSi and 3DS**: the DSpico starts Pico Loader in DSi mode, and Pico Loader runs games with DSi features (for
    example Pokémon Black and White 2) in DSi mode. Pico Loader has no setting to run a game in DS mode instead. A
    trimmed ROM whose DSi parts were removed runs in DS mode (Pico Loader warns about it), and gets save states.
  The status screen shows the mode before the game starts.
- The sound restarts from the beginning of each sound that was playing, since its position cannot be read.
- Some minor graphical glitches may appear after loading a state or closing the menu. They usually go away when the
  game changes scene.
- Settings of the 3D hardware that cannot be read (toon table, fog, edge colors) are not saved. Games set them up
  again, so loading a state in another scene may show wrong 3D colors until the scene changes.
- A game that uses a timer with its own reload value may run that timer at a different speed after a load.
- Games where Pico Loader has no hook for the cheat engine of the arm7 are saved without their sound side.
- The menu shows its interface on the bottom screen with a 2D layer of the game. That layer's rotation and scaling
  settings cannot be read, so a game that changes them once and never again may show that layer wrongly after the
  menu closes (no such game is known yet).

## Tested games

Tested on a DSi XL, in DS mode, with Pico Loader `b9f923e` (develop, after v1.7.1) and Pico Launcher 1.3.0:

| Game                                | Save | Load | Notes                                   |
|-------------------------------------|------|------|-----------------------------------------|
| Mario Kart DS                       | ✅   | ✅   | 3D; also between races and menus        |
| Dragon Ball: Origins                | ✅   | ✅   | 3D                                      |
| Dragon Ball: Origins 2              | ✅   | ✅   | 3D                                      |
| Inazuma Eleven 3: The Ogre          | ✅   | ✅   | 3D                                      |
| Digimon Story: Lost Evolution       | ✅   | ✅   | 2D                                      |
| Pokémon White 2                     | —    | —    | DSi mode on a DSi: cheats only          |

Tested another game, or a DS, DS Lite or 3DS? Please tell how it went with a
[compatibility report](../../issues/new?template=compatibility.yml).

## Roadmap

What comes next, in no fixed order:

- **Save states in DSi mode**, for games with DSi features on a DSi or 3DS (such as Pokémon Black and White 2). This
  needs a much smaller resident part that loads the rest from the SD card, and saving the extra memory (16 MB, so about
  17 MB per state) and hardware of the DSi.
- **More slots** per game, beyond the current 4.
- **Return to Pico Launcher** from the menu, to pick another game without turning the console off.
- **Testing on a DS and a DS Lite**, where every game runs in DS mode, and with more games.

## Building

Requirements: Linux (for example Ubuntu), [Docker Engine](https://docs.docker.com/engine/install/) and Git.

```bash
git clone --recursive <url of this repository> DSInGameMenu
cd DSInGameMenu
./build.sh
```

`build.sh` builds everything inside a [BlocksDS](https://blocksds.github.io/docs/) container and leaves only the
`_pico` folder next to the script.

GitHub Actions runs the same script on every push. Pushing an annotated tag that starts with `v` publishes a release
with the `_pico` folder and the licenses in a zip file. The message of the tag, without its first line, is the
description of the release, followed by the list of changes that GitHub generates. Write it in a file, in Markdown:

```bash
git tag -a v1.1.0 --cleanup=verbatim -F notes.md
git push origin v1.1.0
```

`notes.md` starts with a short title line (for example `DSInGameMenu v1.1.0`), then a blank line and the description.
`--cleanup=verbatim` keeps the Markdown headings, which git removes otherwise.

DSInGameMenu depends on how Pico Loader and Pico Launcher work inside, so a new version of them can break it.
[`.github/upstream-versions.txt`](.github/upstream-versions.txt) lists the versions it was last tested with, and a
weekly workflow opens an issue, with what to test, when one of these projects publishes a newer version.

## How it works

The binaries in `_pico/` are a "parasite" that takes the place of Pico Loader: the launcher boots it as if it were
Pico Loader, and it prepares the menu and then boots the real Pico Loader from `_pico/loader/`. This mechanism, the
resident part that stays in the game's memory, and the cheat menu come from Pico Cheat Menu; its README describes
them in detail.

The save states are in `source/savestates`:

| Folder       | Part                                                                                                  |
|--------------|-------------------------------------------------------------------------------------------------------|
| `common`     | The format of the state file, the data shared between the parts (`SaveStates.h`), and the drawing and fonts used by the menu, the status screen and the save and load screens (`gfx.h`), and the logo (`logo.h`) |
| `resident`   | The arm9 side, part of the resident part: saves and loads memory, VRAM, registers and the thumbnail   |
| `residentLite` | The resident part without save states, for games that run in DSi mode                               |
| `resident7`  | The arm7 side: pauses the arm7 with its sound, saves and loads its memory, reads the clock            |
| `menu`       | The interface of the menu (both pages) and its Save States page                                       |
| `parasite`   | Creates the state file of the game, reads the theme of Pico Launcher and draws the save and load screens |
| `installer`  | Connects the arm7 side to the cheat engine of Pico Loader                                             |

The files of Pico Cheat Menu only call them at a few places, marked with `DSInGameMenu`.

## Credits

- **[Pico Cheat Menu](https://github.com/MattiaSt1/Pico-Cheat-Menu) by Esentasse**: the parasite that boots before
  Pico Loader, the installer that hooks the game's interrupt handler, the resident part that stays in the game's
  memory with its SD card access, the in-game menu with its drawing, and the cheat menu. DSInGameMenu is an altered
  version of it.
- **[Pico Loader](https://github.com/LNH-team/pico-loader) and the DSpico by the LNH team**: Pico Cheat Menu is based
  on Pico Loader, and the arm7 side of the save states runs from its cheat engine.
- **[Pico Launcher](https://github.com/LNH-team/pico-launcher) by the LNH team** (zlib): the look of the interface
  follows it. Its themes give the colors, computed like Pico Launcher does, and its bitmap fonts (`data/fonts`) are
  converted for the menu.
- **[Material Color Utilities](https://github.com/material-foundation/material-color-utilities) by Google** (Apache
  License 2.0), as included in Pico Launcher: computes the Material Design 3 colors of the theme
  (`source/savestates/parasite/material`).
- **[Noto Sans JP](https://fonts.google.com/noto/specimen/Noto+Sans+JP)** (SIL Open Font License 1.1), the font of
  Pico Launcher, see [source/licenses/OFL-NotoSansJP.txt](source/licenses/OFL-NotoSansJP.txt).
- **[libtwl](https://github.com/Gericom/libtwl)** (submodule), **FatFs** by ChaN, the font of the libnds console,
  TLSF, mini-printf and newlib, see [source/licenses](source/licenses).
- **[BlocksDS](https://blocksds.github.io/docs/)**: the toolchain, and libnds as a reference for the clock of the DS.

## License

zlib license, see [LICENSE.txt](LICENSE.txt). The changes to the files of Pico Cheat Menu are marked with
`DSInGameMenu`. Parts by others keep their own licenses: the Material Color Utilities (Apache License 2.0), the
fonts (SIL Open Font License 1.1) and the libraries listed in [source/licenses](source/licenses).
