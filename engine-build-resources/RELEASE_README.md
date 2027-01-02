# ZT1-Engine

**An open-source engine for Zoo Tycoon 1, for 64-bit Windows.**

Zoo Tycoon plays from start to finish: freeform, the tutorials and every scenario, with Marine Mania and Dinosaur Digs if you have them. There are still bugs, so **back up any saves you care about.**

**Why a launcher?** I wanted a one-stop shop for everything, instead of lots of separate downloads and builds, and I didn't want to keep cluttering Zoo Tycoon 1 and making it feel less original. So now it's all in one launcher: the game, the ZT1 Lab, updates and mods. The game itself stays and looks as close to the original as it can, and everything new is just a switch you turn on or off in the launcher.

> **You need your own copy of Zoo Tycoon.** ZT1-Engine comes with **no** Zoo Tycoon art, sound, maps or game files: it plays the copy you have, and never changes your game's folder.

What's new in each version: **https://github.com/AlexC1991/zt1-engine/releases**

---

## What you need

| | |
|---|---|
| **Windows** | 10 or 11, 64-bit |
| **Zoo Tycoon 1** | Your own copy, on this PC. The base game is enough; the Complete Collection works too |

---

## Playing

### With the ZT1 Launcher (beta)

The launcher downloads the game, keeps it up to date, looks after your mods and opens it. New versions come with the launcher from now on. Get **`ZT1-Launcher-Setup-<version>.exe`** from the releases page above. If you've played the installed Alpha, your zoos, settings and mods stay as they are. From the Game Build folder, only your saved zoos carry over: it keeps its own settings, mods and scenario progress.

### The last Alpha, installed

1. Run **`ZT1-Engine-Setup-<version>.exe`**. It installs for you alone, with no admin prompt.
2. Start **ZT1-Engine** from the Start menu.
3. The first time, it looks for Zoo Tycoon. If it can't find it, it asks you to pick the folder that has **`animals.ztd`** and **`zoo.exe`** in it, and remembers it.

v2027.1.1 is the last Alpha: it won't get any newer. Its main menu has a link to the launcher.

### The last Alpha as a folder (the Game Build)

1. Unzip **`ZT1-Game-Build-<version>-win64.zip`** anywhere you like.
2. Run **`start.bat`**. The first time, it finds your Zoo Tycoon (or asks you to pick its folder), copies its files into `build\Release` beside the engine, and starts the game. `start.bat` needs [Python 3](https://www.python.org/downloads/) each time it runs.
3. After that, `start.bat` starts the game straight away.

Its settings, mods and scenario progress stay in the folder. To start over, unzip the Game Build again into a new folder. (`start.bat --clean` keeps only the engine: your settings and every mod go with the copied game files.)

---

## Where your files go

- **Saved zoos:** `Documents\zt1-engine\Saved Games`
- **Snapshots:** `Documents\zt1-engine\screenshots`
- **Settings, mods and scenario progress:** `%LocalAppData%\zt1-engine` (the Game Build keeps its own in its folder)
- **The game itself:** `%LocalAppData%\Programs\ZT1-Engine`, unless you picked another folder in the launcher

Zoos are saved as `.zoo` files the original game can open too. Saving one again in the original drops this engine's own part of it, so keep a copy.

**Moving around:** arrow keys or `W` `A` `S` `D` move, `[` and `]` or the mouse wheel zoom, `Q` and `E` turn the view.

---

## Troubleshooting

**It can't find Zoo Tycoon, or it uses the wrong copy**
In the launcher, open **Settings** and click **Change** beside **Your Zoo Tycoon**. Without the launcher, open `%LocalAppData%\zt1-engine\game-folder.txt` in Notepad, put the full path of the right folder on the first line (the one with `animals.ztd` and `zoo.exe` in it), save it, and start ZT1-Engine again.

**Windows says "Windows protected your PC"**
The setups aren't signed yet, so Windows doesn't know them. Click **More info**, then **Run anyway**.

**Sound is slow, scratchy or muffled**
The engine uses DirectSound by default, because Windows' newer WASAPI audio sounded wrong on some PCs. To try a different audio driver, open a Command Prompt and run:
```
set SDL_AUDIODRIVER=wasapi
"%LocalAppData%\Programs\ZT1-Engine\zt1-engine.exe"
```
This only affects that one launch. It doesn't change anything else on your PC.

**The game runs slowly or the picture looks wrong**
Open Game Options › Display and set **Frame Rate Limit** to 60 (None makes the game draw as fast as it can and keeps your PC busy). A shader mod switches the game to OpenGL at its next start, which is slower; turn it off to go back to Direct3D 11.

**Settings went wrong**
Delete `%LocalAppData%\zt1-engine\zoo.ini`: the next start makes a fresh one. Your saved zoos in `Documents` are not touched.

---

## Reporting bugs

If you find a bug, please report it at **https://github.com/AlexC1991/zt1-engine/issues**. The most useful report shows where the engine differs from the original game:

1. What you did
2. What the original Zoo Tycoon does
3. What the engine did instead

A **screenshot** or your **saved zoo** helps a lot, and so does the **version** you were playing.

---

## Legal and credits

**Zoo Tycoon** is © Microsoft Corporation, developed by Blue Fang Games. This project is **not affiliated with or endorsed by Microsoft or Blue Fang Games**. It ships **none** of the original game's files. You need your own legitimately obtained copy.

**ZT1-Engine** is free and open source under the **MIT License** (see `LICENSE.txt`), © 2025 Wouter (sharkwouter) Wijsman, © 2026 batty251 and the ZT1-Engine contributors.
Source code: https://github.com/AlexC1991/zt1-engine

It uses these open-source libraries: SDL3, SDL3_image, SDL3_mixer, SDL3_ttf, FreeType, libzip, zlib, pe-resource-loader, Dear ImGui (MIT License, © Omar Cornut), AMD FidelityFX FSR 1 and MMPX (MIT License): see `THIRD_PARTY_LICENSES.md`. Portions of this software are copyright © The FreeType Project (www.freetype.org). All rights reserved.

The icon uses [a photo by Magda Ehlers from Pexels](https://www.pexels.com/photo/zebra-s-eye-760958/).

**This software is provided "as is", without warranty of any kind. Use it at your own risk.**
