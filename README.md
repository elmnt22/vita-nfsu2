# Need for Speed Underground 2 — Ultimate Vita Edition

A native PlayStation Vita port of **Need for Speed Underground 2**, rebuilt in C and runs the PC
game's own data on the console. That covers the city, cars, menus, HUD,
speech, music and movies.

The goal is to play like the real game. Menus, HUD, sounds, handling, camera
and controls are rebuilt 1:1 from the shipped game data and from reverse
engineering of the PC executable (`SPEED2.EXE` v1.2). Nothing is redesigned.

**New in v0.3.1: Most Wanted and Carbon cars.** With those games' PC files
on the memory card, 56 of their cars join Underground 2, each with its own
body kits, sounds and liveries. The game now also renders at the Vita's
native 960x544. See [Add-on cars](#cars-56-add-on-cars).

**New in v0.3.0: nothing to convert.** The game streams Bayview, every race
track and both World Expansion cities straight from the original game files,
like the PC game does: just copy the game folders over. Less pop-in, fewer
dropped frames, faster loading.

**New in v0.2.0: the World Expansion.** If you also own Need for Speed Most
Wanted (2005) or Need for Speed Carbon for PC, you can take your Underground 2
car to **Rockport** and **Palmont** at night, with traffic and about 300 race
events between them. See [World Expansion](#world-expansion-most-wanted-and-carbon).

> **Status: in development.** Builds are test builds and may crash or show
> glitches. Many features are confirmed on hardware. The newest ones have so
> far only been checked in the Windows simulator of the Vita build. Please
> report problems with the log files (see [Reporting problems](#reporting-problems)).

> **No game data is included.** This repository has no EA assets and no EA
> code. You need your own legally owned copy of the PC game (and, for the
> World Expansion, of Most Wanted and/or Carbon). This project is not
> affiliated with, authorized or endorsed by Electronic Arts.

Disclosure: Whilst I know a bit of programming and coding, I used AI to help accelerate areas of this port that otherwise would have taken me forever. AI used was Claude Opus.

---

## Contents

- [What's in the port](#whats-in-the-port)
- [What you need](#what-you-need)
- [Installation](#installation)
- [NFSU2 Vita Prep Tool (PC)](#nfsu2-vita-prep-tool-pc)
- [Bringing over a PC save](#bringing-over-a-pc-save)
- [World Expansion: Most Wanted and Carbon](#world-expansion-most-wanted-and-carbon)
- [Settings](#settings)
- [Reporting problems](#reporting-problems)
- [Building from source](#building-from-source)
- [Repository layout](#repository-layout)
- [Credits](#credits)
- [License and legal](#license-and-legal)

---

## What's in the port

- **Career mode.** Free roam of Bayview, the career stages and lock walls,
  races and tournaments, sponsors, SMS messages, the world map and GPS,
  shops found in the city, magazine cover showcases, the crib, the
  status screens, and the career's movies and speech.
- **Quick Race.** Circuit, Sprint, Drag, Drift, Street X, URL, Lap Knockout
  and Free Run, with track and car select, AI opponents and the results
  screen.
- **Driving.** A port of the game's own vehicle handling code, with manual
  and automatic gearboxes, nitrous, turbo, drifting and the original chase
  camera.
- **AI and traffic.** Opponents and traffic run on ports of the game's racer
  and traffic logic.
- **Customization.** The real shop screens: Body Shop, Performance (with the
  dyno), Graphics (paint, vinyls, decals) and Specialties (neon, spinners,
  ICE and more). Includes the visual rating and the Test Track.
- **Front end and HUD.** Built from the game's own FEng menu packages and
  fonts: the main menu over the showroom, profiles and saving, Options,
  Controls, Jukebox and Credits.
- **Audio.** Per-car engine, turbo, shift, skid and collision sounds from the
  game's own sound banks, plus music and speech.
- **Graphics.** The original world shading, car reflections, each car's own
  ground shadow, bloom, regional fog, rain, particles, the speed and nitrous
  blur, and smackable props. The title and loading screens use widescreen
  art.
- **Trophies (optional).** 76 Vita trophies based on the RetroAchievements
  set for the game. Progress is kept in your profile. They can be turned off
  in [Settings](#settings).
- **Fast travel (optional).** A native version of the NFSU2FastTravel PC mod.
  When it is on, choosing **No** on the World Map's GPS prompt puts you at
  that place. Off by default; turn it on in [Settings](#settings).
- **World streaming.** The whole city streams in while you drive.
- **World Expansion (optional).** Two more cities: Rockport (from Need for
  Speed Most Wanted, 2005) and Palmont (from Need for Speed Carbon), at night,
  with traffic, the minimap, world map, GPS, shops and about 300 race events.
  Needs your own PC copy of those games. See
  [World Expansion](#world-expansion-most-wanted-and-carbon).
- **Languages.** The game uses the Vita's system language when the original
  game has it. That covers English, French, German, Italian, Spanish, Dutch,
  Swedish and Danish. Other languages fall back to English.

**Not in the port yet:** Online and LAN play.

---

## What you need

### On the PC side

- **Need for Speed Underground 2 for PC, patched to v1.2.** The port only
  reads the data folders, but it is built and tested against v1.2
  (`SPEED2.EXE` dated Feb 9 2005).
- Optionally, a Windows 10/11 PC for the **NFSU2 Vita Prep Tool**: it checks
  your game files and puts them on the Vita. You can also copy them yourself.

### On the Vita side

- A **PS Vita or PS TV** with **HENkaku / Ensō** custom firmware.
- **VitaShell**, to install the VPK and copy files.
- **`libshacccg.suprx`** extracted to `ur0:data/libshacccg.suprx`. The
  renderer compiles its shaders on the console and needs it. If you don't
  have it yet, extract it with **ShaRKBR33D**.
- About **1.7 GB** free on the memory card for the game data, plus a few
  dozen MB the game adds for its own caches.
- For the World Expansion only: about **1.8 GB** more for the cities and
  up to **920 MB** for the add-on cars, and your own PC copy
  of **Need for Speed Most Wanted (2005)** and/or **Need for Speed Carbon**
  (see [World Expansion](#world-expansion-most-wanted-and-carbon)).
- For trophies only: the **[NoTrpDrm](https://github.com/Yoti/psv_notrpdrm)**
  plugin, listed under `*main` in `ur0:tai/config.txt`. Without it the game
  runs normally and simply reports no trophies.

---

## Installation

### 1. Install the VPK

Copy `NFSU2Vita.vpk` from the [Releases](https://github.com/elmnt22/vita-nfsu2/releases)
page to your Vita and install it with VitaShell. It shows up as
**NFS Underground 2** (title ID `NFSU20001`).

### 2. Copy the game data

The easiest way is the **[NFSU2 Vita Prep Tool](#nfsu2-vita-prep-tool-pc)**:
it checks your game files, then sends only the ones the Vita needs over
Wi-Fi or copies them over USB.
Files already on the Vita are skipped, so sending again later is quick.

To copy by hand instead, copy these folders from your PC install (usually
`C:\Program Files (x86)\EA GAMES\Need for Speed Underground 2`) to
**`ux0:data/NFSU2/`** on the Vita:

| Folder | Size | Contents |
|---|---|---|
| `CARS` | 725 MB | cars, parts, vinyls |
| `CREDITS` | 0.5 MB | credits |
| `FRONTEND` | 36 MB | menus and HUD |
| `GLOBAL` | 22 MB | shared game data |
| `LANGUAGES` | 5 MB | game text (copy the whole folder) |
| `MOVIES` | 228 MB | videos |
| `NIS` | 30 MB | in-game cut scenes |
| `SDATA` | 248 MB | speech and music |
| `SOUND` | 22 MB | sound effects |
| `SUBTITLES` | < 1 MB | subtitles |
| `TRACKS` | 388 MB | the city and race tracks |
| `memcard` | < 1 MB | save/load message text |

You don't need the folders `Support`, `Uninstall` and `#JIMBO`.

When you're done, the Vita should have files such as
`ux0:data/NFSU2/TRACKS/STREAML4RA.BUN`.

The layout on the memory card:

```
ux0:data/NFSU2/
├── CARS/  CREDITS/  FRONTEND/  GLOBAL/  LANGUAGES/  MOVIES/
├── NIS/   SDATA/    SOUND/     SUBTITLES/  TRACKS/  memcard/   <- copied from the PC game
├── cache/      <- shaders, track starts, parts and shop lists (made by the game or the Prep Tool)
├── profiles/   <- your saves
└── logs/        <- logs: latest/ is the current run, plus the last 5 runs by start time
```

### 3. Nothing to convert

The game streams every track straight from the original game files: the
city, the drag strips, the drift venues, Street X and URL. There is no
world conversion step any more. The small caches it needs (each track's
start, the cars' parts lists, the shop screens) are made the first time
they're needed.

### 4. Play

Start **NFS Underground 2** from the LiveArea.

---

## NFSU2 Vita Prep Tool (PC)

`NFSU2VitaPrep.exe` is a single Windows file with nothing to install. It's
on the [Releases](https://github.com/elmnt22/vita-nfsu2/releases) page. It
gets your PC copy of the game ready for the Vita:

- **Checks your game files.** Every file the Vita needs is compared with the
  original game (size and checksum), so a missing, damaged or modded file
  shows up on the PC instead of as a crash on the Vita.
- **Prebuilds a few small caches** while it sends (each track's start, the
  cars' parts lists, the shop screens). This takes a second; without the
  tool the game makes them itself on first use.
- **Puts it on the Vita** over Wi-Fi (FTP) or USB. Only the files the Vita
  needs go over (no `Support`, `Uninstall` or other unused files). Files
  already there are skipped: the tool remembers what it sent to each Vita or
  memory card, so sending again later only sends what changed.
- **Sends the World Expansion** from your Most Wanted and/or Carbon install:
  the maps, the add-on cars, or both (see
  [below](#world-expansion-most-wanted-and-carbon)). They need no
  converting; the tool just checks and copies those games' files.
- **Imports a PC save** (see [below](#bringing-over-a-pc-save)).

The Prep Tool is optional: copying the game folders by hand works the same
(see [step 2](#2-copy-the-game-data)). Use it from the **same release** as
your VPK. If a cache format changes, the Vita ignores cache files from an
older tool and makes them itself.

**Quick start:**

Run **NFSU2VitaPrep.exe**. The window follows the steps from top to bottom:

1. **Your Need for Speed Underground 2 Folder.** The tool finds your NFSU2
   install from the registry. If it doesn't, click **Browse...** and pick
   the game folder (the one with `TRACKS` in it). **Check Game Files** checks
   it on its own; the line beside it tells you whether it's ready.
2. **Optional: World Expansion.** Pick your Most Wanted and/or Carbon
   folder, and tick **Maps**, **Cars** or both. Leave the folders empty if
   you only want Underground 2.
3. **Put It on Your Vita.** Leave **Game files too** ticked the first time
   (about 1.7 GB). Sending checks your game files first. Then either:
   - **Over Wi-Fi:** start an FTP server on the Vita on port **1337** (in
     VitaShell press **SELECT**, or use vitacompanion), type the IP address
     the Vita shows and click **Send to Vita**.
   - **Over USB (faster):** in VitaShell press **START**, pick **USB**
     and connect the Vita. Click **Copy to Memory Card...** and pick the
     memory card's drive.

   **Done!** shows beside the progress bar when it has finished. **Open
   Output Folder** shows the caches, imported saves and logs.

The full guide, with the command line options and troubleshooting, is in
**[docs/PREP_TOOL.md](docs/PREP_TOOL.md)**.

---

## Bringing over a PC save

The Prep Tool can import a career save from the PC game with
**Import PC Save...**. The PC game keeps saves in
`%LOCALAPPDATA%\NFS Underground 2\<name>\<name>`. The imported profile is
sent or copied to `ux0:data/NFSU2/profiles` with the rest. Load it from the
**Profile Manager** in the game. See
[docs/PREP_TOOL.md](docs/PREP_TOOL.md#importing-a-pc-save).

---

## World Expansion: Most Wanted and Carbon

The World Expansion is optional. If you own **Need for Speed Most Wanted
(2005)** and/or **Need for Speed Carbon** for PC, their files add two
things to Underground 2. The two parts work on their own, and one game is
enough:

| Part | What you get | Switch in [Settings](#settings) |
|---|---|---|
| [Maps](#maps-rockport-and-palmont) | **Rockport** (Most Wanted) and **Palmont** (Carbon), at night, with free roam and race events | **World Expansion: Maps** |
| [Cars](#cars-56-add-on-cars) | **56 cars** Underground 2 doesn't have: 31 from Most Wanted, 25 from Carbon | **World Expansion: Cars** |

**No data from those games is included** in this repository or the VPK; you
copy the files from your own install. Nothing is converted on the PC: the
game reads the original files.

### What you need

- Your own PC copy of **Most Wanted (2005)** and/or **Carbon**.
- Free space on the memory card:

  | Part | Most Wanted | Carbon |
  |---|---|---|
  | Maps | about 540 MB | about 1.25 GB |
  | Cars | about 250 MB | about 430 MB |

  The cars also need about 240 MB more, which the game prepares from them
  once.
- A way to copy the files: **VitaShell** (by hand) or the
  [Prep Tool](#nfsu2-vita-prep-tool-pc). Both put the files in the same
  place.

### Maps: Rockport and Palmont

#### What you get

Both cities play by Underground 2's rules. Each one has:

- **Free roam** with traffic, the minimap, the world map and the GPS.
- **Race events** spread around the map: about 156 in Rockport and 140 in
  Palmont. Circuits, sprints and drift races, plus checkpoint, tollbooth,
  speedtrap and lap knockout races, and Palmont's canyon duels, canyon
  sprints and canyon drifts.
- **Shops and the garage**, and smackable props along the roads.
- **Your garage or a fresh start.** The first time you drive into a city,
  the game asks whether to **share your garage** with it (your cars, parts
  and cash) or **start fresh** there with its own career. You can switch
  later.

Not included: cops, heat and pursuits (Underground 2 has none), and
Carbon's pursuit knockout events.

#### Copy by hand (VitaShell)

1. Connect the Vita: in VitaShell press **START** and pick **USB** (or press
   **SELECT** for FTP).
2. Copy these from your PC installs to the memory card, keeping the folders:

   | What | From Most Wanted | From Carbon |
   |---|---|---|
   | To the Vita | `ux0:data/NFSU2/expansion/mw/` | `ux0:data/NFSU2/expansion/carbon/` |
   | City (required) | `TRACKS\STREAML2RA.BUN`, `TRACKS\L2RA.BUN` | `TRACKS\STREAML5RA.BUN`, `TRACKS\L5RA.BUN` |
   | Race events | `GLOBAL\gameplay.bin` | `GLOBAL\gameplay.bin` |
   | Minimap and scenery | `TRACKS\L2RA\MINI_MAP.BIN`, `TRACKS\PrecullerBooBooScript.hoo` | not needed |
   | Size | about 540 MB | about 1.25 GB |

   For example, Rockport's stream ends up at
   `ux0:data/NFSU2/expansion/mw/TRACKS/STREAML2RA.BUN`.

#### With the Prep Tool

1. In the [Prep Tool](#nfsu2-vita-prep-tool-pc), under **Optional: World
   Expansion**, pick your Most Wanted and/or Carbon folder (the one with
   `TRACKS` in it). Installed copies are found by themselves. Leave a box
   empty to skip that game. Each city shows **Ready to send** when its files
   are there.
2. Tick **Maps: Rockport and Palmont** (untick **Cars** if you only want
   the maps).
3. **Send to Vita** or **Copy to Memory Card...**. It checks the files
   against the originals, copies the same files as by hand into the same
   folders, and skips files already there. (**Check Game Files** runs the
   check on its own.)

#### On the Vita

The game finds the files by itself and turns **World Expansion: Maps** on.
Pick **Quick Race → Free Run**; it asks which city you want. The first trip
into each city takes a few minutes longer while the game prepares its
roads, collision and events (shown in % on the loading screen); later trips
load normally. Untick **World Expansion: Maps** in [Settings](#settings) to
hide the cities again. Your Underground 2 career is untouched either way.

#### Which files matter

- The two `.BUN` files of a city are required.
- Without `gameplay.bin`, a city has no race events.
- Without Rockport's `MINI_MAP.BIN` it has no minimap, and without
  `PrecullerBooBooScript.hoo` a few spots may lose scenery for a moment.
- Older releases converted the cities on the PC. Those converted files are
  deleted on the first boot to free the space.

### Cars: 56 add-on cars

#### What you get

- **56 more cars**, only those Underground 2 doesn't already have: 31 from
  Most Wanted and 25 from Carbon.
- They're in **Quick Race, the Car Shop, the garage and the career car
  lot** (by stage). Press **Triangle** at car select for a list of brands
  to jump to.
- **Their own body kits, rims, paint and engine sounds.**
- **Their own liveries:** each game's vinyls, colours and decals, and
  preset looks such as Most Wanted's cover M3 GTR (also offered as variants
  at Quick Race car select). Liveries are kept in separate files next to
  your save, so the save format doesn't change.
- **Driving:** Underground 2's handling with each car's own stats, and the
  same top speed as in their own game.
- **As opponents,** they only race in their own game's city.

#### Copy by hand (VitaShell)

1. Connect the Vita: in VitaShell press **START** and pick **USB** (or press
   **SELECT** for FTP).
2. Copy these from your PC installs to the memory card, keeping the folders.
   Folders marked *whole* are copied with everything in them:

   | What | From Most Wanted | From Carbon |
   |---|---|---|
   | To the Vita | `ux0:data/NFSU2/expansion/mw/` | `ux0:data/NFSU2/expansion/carbon/` |
   | Game data (required) | `GLOBAL\GLOBALB.BUN`, `FRONTEND\FrontB.lzc` | `GLOBAL\GLOBALB.BUN`, `GLOBAL\InGameA.bun`, `FRONTEND\FRONTB1.BUN` |
   | Sounds and plates (*whole*) | `CARS\PLATES`, `SOUND\ENGINE`, `SOUND\MIXMAPS`, `SOUND\SHIFTING`, `SOUND\TURBO` | the same five folders |
   | Car folders in `CARS` (*whole*) | `911GT2`, `911TURBO`, `997S`, `A4`, `BMWM3`, `BMWM3GTR`, `BMWM3GTRE46`, `CAMARO`, `CARRERAGT`, `CAYMANS`, `CLIO`, `CLK500`, `COBALTSS`, `CORVETTE`, `CORVETTEC6R`, `CTS`, `DB9`, `ECLIPSEGT`, `ELISE`, `FORDGT`, `GALLARDO`, `GTI`, `IMPREZAWRX`, `MONARO`, `MURCIELAGO`, `PUNTO`, `RX8SPEEDT`, `SL500`, `SL65`, `SLR`, `VIPER` (31) | `300C`, `997GT3RS`, `997TT`, `BRERA`, `CAMARON`, `CCX`, `CHALLENGER71`, `CHALLENGERN`, `CHARGER06`, `CHARGER69`, `CHEVELLE`, `CORVETTEZ06`, `CUDA`, `EUROPA`, `JAGUARXK`, `LANCEREVO9`, `MAZDASPEED3`, `MR2`, `MURCIELAGO640`, `MUSTANGSHLBYN`, `MUSTANGSHLBYO`, `R32`, `R8`, `ROADRUNNER`, `ZONDA` (25) |
   | Liveries | `CARS\TEXTURES.BIN`, `LANGUAGES\English.bin` | `CARS\VINYLS\VINYLS.BIN`, `CARS\PRECOMPVINYLS\PRECOMPVINYLS.BIN`, `LANGUAGES\English_Frontend.bin`, `LANGUAGES\English_Global.bin` |
   | Size | about 250 MB | about 430 MB |

   For example, the cover M3 GTR's model ends up at
   `ux0:data/NFSU2/expansion/mw/CARS/BMWM3GTRE46/GEOMETRY.BIN`.

#### With the Prep Tool

1. In the [Prep Tool](#nfsu2-vita-prep-tool-pc), under **Optional: World
   Expansion**, pick your Most Wanted and/or Carbon folder. Installed
   copies are found by themselves. Leave a box empty to skip that game.
2. Tick **Cars: 56 add-on cars** (untick **Maps** if you only want the
   cars).
3. **Send to Vita** or **Copy to Memory Card...**. It checks the car files
   against the originals and copies only the files the game reads (a little
   less than by hand) into the same folders, and skips files already there.

#### On the Vita

The game finds the cars by itself and turns **World Expansion: Cars** on.
The first time it sees a new car, it prepares that car once on the loading
screen (shown in %); after that it loads normally. Untick **World
Expansion: Cars** in [Settings](#settings) to hide the cars again.

#### Which files matter

- The game data files are required.
- A car turns up once its folder's `GEOMETRY.BIN` is there, so you can copy
  only the cars you want.
- Only copy the car folders named above: the whole `CARS` folders are much
  bigger (about 370 MB for Most Wanted and 1.25 GB for Carbon), and the
  other cars are ones Underground 2 already has.
- Keep the sound folders whole: they hold every car's engine, gear-change
  and turbo sounds.
- Without the livery files, the cars only get paint, rims and body kits.

### Good to know

- The World Expansion is **new and has had little hardware testing**. Some
  busy spots can drop below 30 FPS. Logs from either city are very welcome
  (see [Reporting problems](#reporting-problems)).
- Leave the copied files in place: the game plays from them.

---

## Settings

Tap **Settings** on the game's LiveArea screen, or hold **L + R** while the
game starts. A small menu opens before the game loads:

| Setting | What it does |
|---|---|
| **Logs** | On by default. Off stops `log.txt` and `perf.csv` from being written. `boot.txt` and `crumbs.txt` are always kept. |
| **Frame rate** | **30 FPS** (default, locked and even) or **Unlocked** (up to 60, varies; experimental). |
| **Fast travel** | Off by default. On: on the World Map, choosing **No** on the GPS prompt takes you straight to that place (`fasttravel.txt`). |
| **Ignore Visual Rating** | Off by default. On: in the career, DVD covers unlock without needing their star rating, so the Visual Rating no longer holds up a stage (`novisrating.txt`). The cover still pays by your rating. |
| **Trophies** | Off by default. On: trophies are reported to the system (`trophies.txt`; needs the NoTrpDrm plugin). Off, progress is still saved in your profile and is reported when you turn them on. |
| **Full detail** | Off by default: the lighter mix for a steady 30 FPS downtown (road reflection redrawn every second frame, fewer traffic cars, half the particle rate). On: the original rates (`fulldetail.txt`). |
| **World Expansion: Maps** | On by itself once a city's files are on the memory card ([Maps](#maps-rockport-and-palmont)): Free Run offers Rockport and Palmont. Off hides them again (`expansion/off.txt`). The right side shows which cities are on the memory card. |
| **World Expansion: Cars** | On by itself once any Most Wanted or Carbon car is on the memory card ([Cars](#cars-56-add-on-cars)): the cars show up in every car list. Off hides them again (`expansion/cars_off.txt`). The right side shows which games' cars are there. |
| **Reset caches** | Deletes `ux0:data/NFSU2/cache`: shaders, track starts, parts and shop lists. Your profiles and options are kept. The game makes them again when it needs them. |

**Start Game** (or START) saves the settings and restarts the game.

The in-game controls use the original game's gamepad defaults. You can
change them in **Options → Controls**.

---

## Reporting problems

Open an [issue](https://github.com/elmnt22/vita-nfsu2/issues). The game
writes its logs to `ux0:data/NFSU2/logs/`:

- `latest/`: the current run (or the last one, if the game is closed)
- `2026-11-17_21-05-33/` and so on: the 5 runs before it, named by the time
  each one started. Older runs are deleted.

Each folder has `log.txt`, plus `boot.txt` and `crumbs.txt` (startup and the
last steps before a crash). If the game crashed, the crash is in `latest/`
until you start the game again, then in the newest dated folder.

Attach that folder's files to the issue, plus a screenshot for a visual problem. For a
Prep Tool problem, attach `convert_log.txt` from its output folder
(`NFSU2 Vita Prep`).

---

## Building from source

You only need this to build the port yourself. Players can use the
release files.

**Requirements:** a native-Windows [VitaSDK](https://vitasdk.org/) and a
bash shell (Git Bash works). The simulator and the Prep Tool also need
[zig](https://ziglang.org/) (`zig cc`) and SDL2. The patched vitaGL is
included in `vita/lib/`.

```sh
VITASDK=E:/vitasdk ./vita/build_vita.sh   # -> vita/build/NFSU2Vita.vpk (+ eboot.bin)
./sim/build_sim.sh                        # Windows simulator of the Vita build
./converter/build_converter.sh            # -> converter/build/NFSU2VitaPrep.exe
```

- The **simulator** (`sim/`) runs the Vita build on Windows at the Vita's
  resolution and memory limits, for testing flow and UI without a console.
  See [sim/README.md](sim/README.md).
- [vita/PORTING_NOTES.md](vita/PORTING_NOTES.md) covers the Vita specifics:
  memory, streaming, the renderer, shaders and logs.
- [converter/README.md](converter/README.md) has the Prep Tool's developer
  notes, including what it writes and when it needs a rebuild.
- [docs/DEVELOPER_GUIDE.md](docs/DEVELOPER_GUIDE.md) and
  [docs/FORMATS.md](docs/FORMATS.md) cover the engine and the game's file
  formats.

The desktop `Makefile` comes from the OpenUG2 base engine. The port's
supported targets are the three scripts above.

---

## Repository layout

| Path | Contents |
| --- | --- |
| `src/` | Game code: engine, world streaming, rendering, physics (`n2sim`), AI, career, front end (FEng), HUD, shops, audio, speech, movies, profiles |
| `vita/` | Vita platform layer (an SDL subset on vitaGL / SceCtrl / SceAudio), boot settings menu, build script, LiveArea assets, vendored vitaGL |
| `sim/` | Windows simulator of the Vita build, plus self-tests in `sim/test/` |
| `converter/` | NFSU2 Vita Prep Tool: game file check, cache builders, PC save import, FTP / USB send |
| `tools/` | Asset dump/audit tools, LiveArea and loading-screen art helpers |
| `docs/` | Player guide for the Prep Tool, file format notes, developer guide |
| `third_party/` | Dear ImGui (desktop debug UI) |

---

## Credits

- **[OpenUG2](https://github.com/whoismept/OpenUG2)** by **whoismept** and
  contributors. It is the open, from-scratch NFSU2 engine this port is built
  on and provides the asset parsers and the base engine. This repository
  keeps its history.
- **[vitaGL](https://github.com/Rinnegatamante/vitaGL)** by Rinnegatamante,
  and the **[VitaSDK](https://vitasdk.org/)** team.
- **[VitaShell](https://github.com/TheOfficialFloW/VitaShell)** and
  **HENkaku / Ensō** by TheFloW and contributors. Players need them to run
  homebrew.
- **ShaRKBR33D** / **SharkF00D** for extracting `libshacccg.suprx`.
- **[vitacompanion](https://github.com/devnoname120/vitacompanion)** by
  devnoname120, for FTP and remote launch during development.
- **[minimp3](https://github.com/lieff/minimp3)** by lieff.
- **[NFSU2FastTravel](https://github.com/CrabJournal/NFSU2FastTravel)** by
  CrabJournal, the PC mod the fast travel option is based on.
- **BigWeedSmokerMan** for the
  [RetroAchievements set](https://retroachievements.org/game/5613) the
  trophy list is based on.
- The author of the **Widescreen Start/Loading Screen** mod
  ([nfsmods.xyz/mod/3786](https://nfsmods.xyz/mod/3786)) for the wide
  title and loading art used in the VPK. The art is not in this repository.
- **[NoTrpDrm](https://github.com/Yoti/psv_notrpdrm)** by Yoti, which lets
  homebrew unlock trophies.
- **[Dear ImGui](https://github.com/ocornut/imgui)** by Omar Cornut.
- **Electronic Arts / EA Black Box** for the original game.

## License and legal

The code is licensed under the
**[PolyForm Noncommercial License 1.0.0](https://polyformproject.org/licenses/noncommercial/1.0.0)**
(see [LICENSE](LICENSE)). You may use, change and share it for noncommercial
purposes. **Commercial use is not allowed.** The original OpenUG2 code this
port started from was released under the MIT License and stays available
under it; the MIT text is kept in [LICENSE](LICENSE). Third-party code keeps
its own license.

Need for Speed, Need for Speed Underground 2, Need for Speed Most Wanted and
Need for Speed Carbon are trademarks of Electronic Arts. All game content
belongs to its owners. This project ships none of it: the port loads the
data from your own copies at runtime, and the World Expansion's cities are
converted on your own PC from your own installs.
