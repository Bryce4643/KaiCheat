<p align="center">
  <img src="manager/icon.jpg" alt="KaiCheat" width="200">
</p>

# KaiCheat

Atmosphère-format cheats for Switch 1 games on a Switch 2 running kaiHEN,
with an in-game menu to turn them on and off, and button-combo hotkeys.
**KaiCheat Manager**, an hbmenu app, installs KaiCheat and cheat files for
your games and downloads cheats for them.

> **Status:** cheats, the in-game menu, the FPS counter, the 60 FPS and CPU
> boost options and KaiCheat Manager work on hardware. The logs say how far
> each part got: `sdmc:/kaihen/kaicheat/log.txt` (in game) and
> `sdmc:/switch/kaicheat-manager/log.txt` (the app).

## Quick start

1. Download `kaicheat-manager.nro` from
   [Releases](../../releases/latest).
2. Copy it to `sdmc:/switch/kaicheat-manager/kaicheat-manager.nro`.
3. Open **KaiCheat Manager** from hbmenu, pick a game and choose
   **Download cheats** (or **Download all** for every installed game).
   This also installs KaiCheat into the game.
4. Start the game and press **L + D-Pad Down + R-Stick (click)** to open the
   cheat menu.

After updating the app, choose **Set up all** once so every game gets the
new KaiCheat too.

## How it works

kaiHEN's own route for cheat programs, RO's `ro:dmnt` service, does not fit
Switch 1 games. It cannot reach a game's heap, where most pointer cheats
write. It also only finds games that kaiHEN's attach module was added to,
which happens only for Switch 2 (`04…`) program IDs.

KaiCheat runs **inside the game** instead. kaiHEN's LayeredFS adds a game's
`exefs/subsdkN` files to its code. So KaiCheat is a small `subsdk` module,
built like kaiHEN's attach module, that rtld loads with the game. Before the
game's `main` runs, it:

1. opens `ldr:ro` and attaches the game to RO, as the attach module does.
   This also makes the game visible to `ro:dmnt` plugins;
2. gets HEN's FS root through RO and reads its config and the game's cheat
   file from the SD card;
3. redirects the game's imports of `nn::hid::GetNpadState(s)`, to see and
   block the controllers, and of `nvnBootstrapLoader`, to draw the menu;
4. starts a thread that runs the cheats every 16 ms with a reimplementation
   of Atmosphère's cheat VM.

Data writes (heap, main's `.data`) go straight to memory. Every access is
checked against the memory map first, so a cheat with a stale pointer fails
softly instead of crashing the game. Code patches go through RO's WriteCode.
When a cheat that patched code is turned off, its original instructions are
put back.

The menu is a panel drawn by the CPU. Just before the game presents a
frame, it is copied into the frame with one NVN buffer-to-texture copy. That
needs no shaders, so it doesn't depend on how the game renders.

## Building

Needs devkitPro with devkitA64 and libounce (the ounce devkit). From this
folder, in devkitPro's MSYS2 shell:

```sh
make                                # build/subsdk9 (the in-game module)
make manager                        # build/kaicheat-manager.nro, with the module inside
make test HOSTCC=clang EXE=.exe     # host tests of the parser and VM
make manager-test HOSTCC=clang EXE=.exe   # host tests of the app's JSON and file code
```

devkitPro's rules for apps cannot handle spaces in paths, so `make manager`
builds the app in a copy under `MANAGER_WORK` (`/tmp/kaicheat-manager`).

The module alone also builds from Git Bash: `make DEVKITPRO=/c/devkitPro`.
If gcc then says `Cannot create temporary file in C:\WINDOWS\`, also pass
`TMP=%TEMP% TEMP=%TEMP%` (a writable folder) to make.

## KaiCheat Manager

Put `kaicheat-manager.nro` in `sdmc:/switch/kaicheat-manager/` and open it
from hbmenu. It lists your installed games, with their cheat files and
whether KaiCheat is installed for them. Switch 2 games (`04…` title IDs)
are left out, since KaiCheat runs Switch 1 games; a Switch 1 game's
Switch 2 Edition is handled with the game.

- **Download cheats** (per game, or *for all installed games*): finds the
  build ID of the installed version and downloads its cheats from
  [switch-cheats-db](https://github.com/HamletDuFromage/switch-cheats-db),
  a daily mirror of GBAtemp's cheat collection and of
  ChanseyIsTheBest's 60 FPS/resolution/graphics cheats. It saves them as
  `kaihen/contents/<id>/cheats/<BID>.txt` and installs KaiCheat for the game.
  Downloading for all games leaves games that already have a cheat file for
  their version alone. All credit for the cheats goes to their authors.
- **Install a cheat file from the SD card:** pick any `.txt`. The app works
  out the game and version from the file's header line, its name
  (`<BID>.txt`) or its folder (`<TID>/cheats/`), or asks which game it is
  for. It warns when the file is for another version of the game.
- **Install or update KaiCheat for every game with cheats**, including
  games whose cheats are in `atmosphere/contents`. After you update the
  app, this also updates KaiCheat in every game.
- **Per game:** install, update or remove KaiCheat; see a cheat file's
  entries; delete cheat files.

The build ID of the installed version comes from, in this order:
1. the game's code (its `main`, with the update applied);
2. `sdmc:/kaihen/kaicheat/games/<id>.txt`, which KaiCheat writes when the
   game runs;
3. the database's list of versions, from the installed version number.

Downloads use the console's own TLS service. If it cannot verify GitHub's
certificate, the app asks before retrying without the check.

## Installing for a game by hand

KaiCheat Manager does this for you. You need kaiHEN with LayeredFS on (the
default). For each game:

```
sdmc:/kaihen/contents/<program id>/exefs/subsdk9       <- build/subsdk9
sdmc:/kaihen/contents/<program id>/cheats/<BID>.txt    <- the cheat file
sdmc:/kaihen/config/kaicheat.ini                       <- optional, see kaicheat.ini
```

`tools/stage_sd.py` builds that layout from cheat files. It reads the TID
and BID from the file's header line or name:

```sh
python tools/stage_sd.py E:/ ../03FD1524E17A841C.txt
```

`dist/sdcard/` already has Sonic Mania (`01009AA000FAA000`) staged from
`03FD1524E17A841C.txt`. Copy its contents to the root of the SD card.

Notes:
- The program ID folder is the one the game runs with on Switch 2. For a
  Switch 1 game it is the Switch 1 title ID. `sdmc:/kaihen/layeredfs/status.txt`
  names it after a launch. For a game with a Switch 2 Edition (`04…` ID),
  KaiCheat still looks for cheats under the `01…` ID.
- The BID is the first 8 bytes of the game's main build ID, as in
  Atmosphère's cheat folders. It is specific to the game's version.
- KaiCheat also reads `sdmc:/atmosphere/contents/<id>/cheats/`, so an
  existing Atmosphère cheat folder works if copied over as is. The module
  itself still has to go in `kaihen/contents/<id>/exefs/`.
- If a mod already uses `subsdk9`, name KaiCheat `subsdk8` (any
  `subsdk0`-`subsdk9` works; LayeredFS renumbers them).
- To remove it, delete `exefs/subsdk9`.
- KaiCheat writes `sdmc:/kaihen/kaicheat/games/<id>.txt` (the game's build
  ID) each time a game starts, for KaiCheat Manager.

## Using it

- **Menu:** press **L + D-Pad Down + R-Stick (click)** in game (change it
  with `open_combo`). **Up/Down** moves, **A** toggles, **L/R** pages, **X**
  turns everything off, **B** closes, **Y** frame rate counter, **−** Force
  60 FPS, **+** CPU boost. The game gets no input while the menu
  is open. Your choices are saved to `toggles.txt` next to the cheat file,
  in Atmosphère's format, and restored next launch. The menu's title is the
  game's name, which KaiCheat Manager saves for KaiCheat
  (`sdmc:/kaihen/kaicheat/games/<id>.name`); before the Manager has run
  since KaiCheat was installed, it says "KaiCheat". Chips next to it show
  how many cheats are on, and whether Force 60 FPS and CPU boost are on.
  1080p frames get a larger menu (`scale`: 0 auto, 1 small, 2 large).
- **Frame rate counter:** **Y** in the menu (or `fps_counter = 1` under
  `[menu]`) shows the frame rate at the top right, and the CPU clock. The
  frame rate is green near the rate the game aims for (its *present
  interval*: 1 means every screen refresh, up to 60 FPS; 2 every other one,
  at most 30), yellow below and red far below. Useful to check 60 FPS
  cheats. The log also records the frame rate 15 s in, and every present
  interval the game sets.
- **Force 60 FPS:** **−** in the menu makes the game present every screen
  refresh (present interval 1), whatever it asks for. It is saved per game
  (`sdmc:/kaihen/kaicheat/games/<id>.ini`). Games that pace their logic by
  frames run too fast with it; turn it off again for those. The 60 FPS
  cheats in the database for some games (for example Dying Light and
  Assassin's Creed II) write the graphics driver's own settings, which are
  laid out differently on Switch 2, so this replaces them.
- **CPU boost:** **+** in the menu raises the CPU from 1100 MHz (what Switch
  1 games get) to 1702 MHz, the rate the firmware itself uses while games
  load (it may round it to a nearby step, such as 1689). It is for games
  held back by the CPU: if lowering the graphics settings does not raise the
  frame rate, the CPU is the limit. Only the CPU is raised, because on
  Switch 2 raising the GPU or memory clock makes the firmware halve the CPU.
  The setting is saved per game. With the counter on, the CPU's clock shows
  after the frame rate (`CPU 1689+`). The boost uses more battery and runs
  warmer. If the system lowers the CPU below stock (heat, power), KaiCheat
  leaves it alone instead of raising it again, and logs it. The clock stays
  raised after the game closes. The next game that starts with the boost off
  puts it back, and so does **CPU clock** in KaiCheat Manager.
- **Hotkeys:** a cheat whose name contains a button combo in angle brackets
  is toggled by that combo, with a notice on screen:
  `[Invincibility <ZL+ZR+DDOWN>]`. To give any cheat a hotkey, edit its name
  in the `.txt`. Buttons: `A B X Y L R ZL ZR LS RS PLUS MINUS DLEFT DUP
  DRIGHT DDOWN SL SR`.
- **Master codes** (`{...}` as the first entry) always run. Entries with no
  codes, such as a title line, show as labels.
- Cheats start **off**, unless `enabled_by_default = 1` or `toggles.txt`
  says otherwise.

## Troubleshooting

Read `sdmc:/kaihen/kaicheat/log.txt`. It is rewritten at each launch.

| Log shows | Meaning |
| --- | --- |
| no log file at all | The module did not load, or could not reach RO/HEN. Check that LayeredFS is on and that the folder is the game's ID (`kaihen/layeredfs/status.txt`). |
| `cannot open ldr:ro` / `AttachProcess failed` | The game's SDK has no `nn::sm` client that KaiCheat could use. Note that without RO there is also no log, so this line only appears in rare cases. |
| `no cheat file for …` | Wrong folder or BID. The log line just before it prints the expected path. |
| `hooked 0 input import(s)` | The game reads controllers in a way KaiCheat doesn't wrap. Hotkeys and the menu won't work; cheats still run. |
| `hooked 0 NVN import(s)` / `overlay disabled` | No menu for this game. Hotkeys still work. |
| `texture format 0x… is not supported` | The game presents an HDR/float frame. No menu, hotkeys still work. |
| menu upside down or mirrored | The line `window origin mode …` says which way KaiCheat expected the frames. Under `[menu]`, set `flip_y = 1` if the menu is only upside down, `flip_x = 1` if only mirrored, or set `orientation` (`auto`, `normal`, `flip_y`, `flip_x`, `rotate_180`). |
| `cheat VM stopped … at word …` | That cheat has a bad opcode or unbalanced conditionals. |
| `write of … at … failed ('cheat', word …): region … type … perm …` | That cheat writes memory KaiCheat cannot write there. A small address (like `f14`) means a pointer in its chain is null: the cheat does not fit this game version or Switch 2. |
| a cheat is on but does nothing | Check that the file's BID matches the game (the log prints the BID it looked for). Some cheats, such as 60 FPS ones, change a setting the game reads only when it starts or loads an area: turn it on, then load a save or restart the game (your choices are saved). |
| `clocks: cannot open clkrst` / `cannot open the CPU clock` | CPU boost is unavailable on this setup; nothing else is affected. |
| `clocks: CPU boost on: … now 1100 MHz` | The firmware refused the rate. Send the log line `clocks: CPU at … possible …`, which lists the rates it accepts. |
| `HAS AN INVALID OPCODE (disabled)` | That cheat is skipped; it would stop the others on Atmosphère too. |

## Limits

- Cheats target a game version (BID). A Switch 1 cheat works when the game
  runs the same Switch 1 build. Heap-relative cheats also assume the same
  heap layout, which the Switch 2 may not give.
- `FF0`/`FF1` (pause/resume the game) do nothing. `FFF` (debug log) writes
  to KaiCheat's log.
- Only 64-bit games.
- KaiCheat uses about 1.1 MB of the game's memory for itself. While the menu
  is shown, it also takes about 1.8 MB from the game's allocator.

## Source

| File | |
| --- | --- |
| `source/main.c` | init (DT_INIT), cheat loading, the cheat thread |
| `source/vm.c` | the cheat VM (Atmosphère's opcodes 0-A, C0-C4, FF0/FF1/FFF) |
| `source/cheats.c` | cheat file, hotkeys in names, `toggles.txt` |
| `source/memory.c` | checked memory access, code writes through RO, restore journal |
| `source/modules.c` | finding main and its build ID; redirecting GOT imports |
| `source/input.c` | `nn::hid` wrappers |
| `source/overlay.c` | NVN hooks and the copy into the frame |
| `source/clocks.c` | CPU boost through the system's clkrst service |
| `source/ui.c` | menu, hotkeys, the menu's and counter's layout |
| `source/ro.c`, `source/fs.c` | kaiHEN RO session; minimal fsp-srv client |
| `common/paint.c` | drawing shared by the overlay and the Manager: anti-aliased shapes, images, text |
| `source/fonts.c`, `manager/source/fonts.c` | pre-rendered fonts, by `tools/genfonts.py` from `tools/fonts/` |
| `manager/source/main.c` | KaiCheat Manager's screens |
| `manager/source/games.c`, `buildid.c` | installed games; the installed version's build ID |
| `manager/source/install.c`, `cheatfile.c` | files on the SD card; identifying cheat files |
| `manager/source/net.c`, `json.c`, `dbparse.c`, `download.c` | HTTPS through the system's ssl service; the cheat database |
| `manager/source/gfx.c`, `icons.c` | framebuffer drawing; game icons (JPEG through `stb_image.h`) |
| `tests/overlay_preview.c`, `tests/manager_preview.c` | draw the menu and the Manager's screens on a PC (`make preview`) |

KaiCheat is GPL-2.0-only, like kaiHEN. `include/` has kaiHEN's ISC-licensed
libkaihen headers. The cheat VM follows the behavior of Atmosphère's
`dmnt` VM (GPLv2). The NVN declarations follow open-ead/nnheaders (MIT).
The fonts are Noto Sans (SIL Open Font License 1.1) and Material Icons
(Apache License 2.0), with their licenses in `tools/fonts/`. The Manager
decodes icons with stb_image by Sean Barrett (public domain).
