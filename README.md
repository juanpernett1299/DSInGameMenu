# DSInGameMenu

An in-game menu for [Pico Loader](https://github.com/LNH-team/pico-loader) on the DSpico, with **save states** and
**cheats**. It pauses the game, so you can save the exact moment you are in, load it back later, or turn cheats on and
off without restarting.

DSInGameMenu is built on [Pico Cheat Menu](https://github.com/MattiaSt1/Pico-Cheat-Menu) by Esentasse, which provides
the way the menu gets into the game and the whole cheat menu. See [Credits](#credits) for what comes from where.

## Features

- **Save states** for games running in DS mode:
  - 4 slots per game, each with the date and time of the save and a thumbnail of the screen.
  - Both processors of the DS are saved: the game continues exactly where it was, with its music and sound effects.
  - Quick save and load with button combinations, in the selected slot.
  - Works in 3D games: a save waits for a moment when the 3D hardware is idle.
- **Cheats**: every cheat of the game from `usrcheat.dat`, with folders and notes, as in Pico Cheat Menu.
- No ROM is patched and Pico Loader does not need to be rebuilt.

## Controls

| Buttons                       | Action                                                       |
|-------------------------------|--------------------------------------------------------------|
| **L + R + Down + Select**     | Open the menu (the combination can be changed, see below)    |
| **L + R + Up + Select**       | Save to the selected slot                                    |
| **L + R + Right + Select**    | Load the selected slot                                       |

The game is paused while the menu is open. **L** and **R** switch between the two pages of the menu.

### Save States page

| Button       | Action                                                                  |
|--------------|-------------------------------------------------------------------------|
| Up / Down    | Select a slot                                                           |
| Left / Right | Choose between **Save** and **Load** (shown at the bottom left)         |
| A            | Save or load. Loading, or saving over a used slot, asks for a second A  |
| B            | Close the menu                                                          |

Each slot shows the date of its save and its number. The newest one is green and marked "last". Below the slots, the
selected slot shows its thumbnail, the full date and how long ago it was saved. The selected slot is also the one that
the quick save and load combinations use.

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

### Colors while saving or loading

While a state is saved or loaded, both screens show a color:

| Color   | Meaning                                                                                   |
|---------|-------------------------------------------------------------------------------------------|
| Blue    | Saving or loading                                                                         |
| Green   | Done                                                                                      |
| Yellow  | Done without the sound side of the game (this game has no hook for it); after loading, the music may not continue |
| Cyan    | Done without the sound side: it did not answer in time                                    |
| Orange  | Done without the sound side: it could not be written                                      |
| Magenta | Not saved: the game was busy drawing 3D for a whole second. Try again                     |
| Red     | Failed: the slot is empty or from another version, the SD card failed, or the game runs in DSi mode |

## Installation

1. Copy the `_pico` folder from the build to the root of the SD card.
2. Put your own Pico Loader binaries (`picoLoader7.bin` and `picoLoader9.bin`) in `_pico/loader/`.
   The fork must support cheats passed by the launcher (API version 3).
3. Put the other Pico Loader files (`aplist.bin`, `savelist.bin`, `patchlist.bin`) and, for cheats, your
   `usrcheat.dat` in `_pico/`.

The menu creates these files on the SD card:

- `_pico/states/<name of the .nds>.rts`: the save states of each game, about 19 MB per game. It is created the first
  time the game starts.
- `_pico/cheatmenu.bin`: the menu and the game's code while the menu is open.
- `_pico/cheatmenu-hotkey.bin`: the combination of the menu, when it is changed.

## Status screen

While a game starts, the top screen shows the progress. Hold **Down** there to change the combination that opens the
menu:

1. Release all buttons, then press the buttons to include. Each press adds or removes a button.
2. Hold **Start alone for one second** to save. A short Start press adds or removes Start from the combination.
3. After saving, press **A** to continue starting the game.

To leave without saving, hold **B alone for two seconds**. Hold **B alone for five seconds** to restore the default
**L + R + Down + Select**. Supported buttons are A, B, L, R, Start, Select and the D-pad.

To turn the menu off for all games, create an empty file named `parasite-transparent` in `_pico/`.
`_picoboot.nds`, the boot file of the DSpico, always starts without the menu.

## Limitations

- Save states only work in DS mode. On a DSi, games with DSi features (for example Pokémon Black and White 2) start
  in DSi mode: they get the cheat menu only, and the Save States page shows that save states are not available. In DSi
  mode there may not be enough room for the save states where Pico Loader places the resident part.
- The sound restarts from the beginning of each sound that was playing, since its position cannot be read.
- Settings of the 3D hardware that cannot be read (toon table, fog, edge colors) are not saved. Games set them up
  again, so loading a state in another scene may show wrong 3D colors until the scene changes.
- A game that uses a timer with its own reload value may run that timer at a different speed after a load.
- Games where Pico Loader has no hook for the cheat engine of the arm7 are saved without their sound side (yellow).

## Tested games

Tested on a DSi XL, in DS mode:

| Game                                | Save | Load | Notes                                   |
|-------------------------------------|------|------|-----------------------------------------|
| Mario Kart DS                       | ✅   | ✅   | 3D; also between races and menus        |
| Dragon Ball: Origins                | ✅   | ✅   | 3D                                      |
| Dragon Ball: Origins 2              | ✅   | ✅   | 3D                                      |
| Inazuma Eleven 3: The Ogre          | ✅   | ✅   | 3D                                      |
| Digimon Story: Lost Evolution       | ✅   | ✅   | 2D                                      |
| Pokémon White 2                     | —    | —    | DSi mode on a DSi: cheats only          |

## Building

Requirements: Windows, [Docker Desktop](https://www.docker.com/products/docker-desktop/) (running) and Git.

```bash
git clone --recursive <url of this repository>
```

Then run `Build.bat`. It builds everything inside a [BlocksDS](https://blocksds.github.io/docs/) container and leaves
only the `_pico` folder next to the script.

## How it works

The binaries in `_pico/` are a "parasite" that takes the place of Pico Loader: the launcher boots it as if it were
Pico Loader, and it prepares the menu and then boots the real Pico Loader from `_pico/loader/`. This mechanism, the
resident part that stays in the game's memory, and the cheat menu come from Pico Cheat Menu; its README describes
them in detail.

The save states are in `source/savestates`:

| Folder       | Part                                                                                                  |
|--------------|-------------------------------------------------------------------------------------------------------|
| `common`     | The format of the state file and the data shared between the parts (`SaveStates.h`)                   |
| `resident`   | The arm9 side, part of the resident part: saves and loads memory, VRAM, registers and the thumbnail   |
| `residentLite` | The resident part without save states, for games that run in DSi mode                               |
| `resident7`  | The arm7 side: pauses the arm7 with its sound, saves and loads its memory, reads the clock            |
| `menu`       | The Save States page of the menu                                                                      |
| `parasite`   | Creates the state file of the game before it starts                                                   |
| `installer`  | Connects the arm7 side to the cheat engine of Pico Loader                                             |

The files of Pico Cheat Menu only call them at a few places, marked with `DSInGameMenu`.

## Credits

- **[Pico Cheat Menu](https://github.com/MattiaSt1/Pico-Cheat-Menu) by Esentasse**: the parasite that boots before
  Pico Loader, the installer that hooks the game's interrupt handler, the resident part that stays in the game's
  memory with its SD card access, the in-game menu with its drawing, and the cheat menu. DSInGameMenu is an altered
  version of it.
- **[Pico Loader](https://github.com/LNH-team/pico-loader) and the DSpico by the LNH team**: Pico Cheat Menu is based
  on Pico Loader, and the arm7 side of the save states runs from its cheat engine.
- **[libtwl](https://github.com/Gericom/libtwl)** (submodule), **FatFs** by ChaN, the font of the libnds console,
  TLSF, mini-printf and newlib, see [source/licenses](source/licenses).
- **[BlocksDS](https://blocksds.github.io/docs/)**: the toolchain, and libnds as a reference for the clock of the DS.
- **Juan David Pernett**: the save states, their menu page, and the fixes for the boot on the DSi and for DS-only games
  built with SDK 5.

## License

zlib license, see [LICENSE.txt](LICENSE.txt). The changes to the files of Pico Cheat Menu are marked with
`DSInGameMenu`.
