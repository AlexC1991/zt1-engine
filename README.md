<div align="center">

<pre>
            _____________ __&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;
           |___  /__   __/_ |&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;
              / /   | |   | |&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;
             / /    | |   | |&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;
            / /__   | |   | |&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;
           /_____|  |_|   |_|&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;
&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;
 ______ _   _  _____ _____ _   _ ______&nbsp;
|  ____| \ | |/ ____|_   _| \ | |  ____|
| |__  |  \| | |  __  | | |  \| | |__&nbsp;&nbsp;&nbsp;
|  __| | . ` | | |_ | | | | . ` |  __|&nbsp;&nbsp;
| |____| |\  | |__| |_| |_| |\  | |____&nbsp;
|______|_| \_|\_____|_____|_| \_|______|
</pre>

**An open-source engine for Zoo Tycoon 1 on modern Windows: the original game, rebuilt to 2026 standards, for everyone to play, mod and improve.**

<a href="https://github.com/AlexC1991/zt1-engine/releases"><img alt="Latest release" src="https://img.shields.io/github/v/release/AlexC1991/zt1-engine?include_prereleases&style=for-the-badge&color=2e7d32"></a> <img alt="Status: beta" src="https://img.shields.io/badge/status-beta-yellow?style=for-the-badge"> <img alt="Platform: Windows" src="https://img.shields.io/badge/platform-Windows%2010%20%2F%2011-0078d4?style=for-the-badge"> <a href="LICENSE.txt"><img alt="License: MIT" src="https://img.shields.io/badge/license-MIT-blue?style=for-the-badge"></a>

<a href="#getting-it">Get it</a> &nbsp;&middot;&nbsp; <a href="#what-works-now">What works</a> &nbsp;&middot;&nbsp; <a href="#modding">Modding</a> &nbsp;&middot;&nbsp; <a href="#contributing">Contribute</a> &nbsp;&middot;&nbsp; <a href="#roadmap">Roadmap</a> &nbsp;&middot;&nbsp; <a href="#q--a">Q &amp; A</a> &nbsp;&middot;&nbsp; <a href="#community-forks--related-projects">Forks</a>

<br>

<img src="docs/screenshots/main_menu.jpg" alt="The ZT1-Engine main menu" width="720">

<sub>The ZT1-Engine main menu, drawn from your own copy of Zoo Tycoon.</sub>

</div>

Think of it as OpenRCT2 for Zoo Tycoon. The original game is the spec. Every rule (animal happiness, guest needs, the zoo rating, prices, research, escapes, predators) is recovered from the original `zoo.exe` and checked against it, not guessed. The game plays as it always did, only on today's PCs, at any window size, with bugs fixed and with optional extras you can switch on.

> [!NOTE]
> You need your own copy of Zoo Tycoon. The engine ships **none** of the game's art, sound or files: it plays the copy on your PC.

> [!IMPORTANT]
> **Status: moving from alpha to beta.** Zoo Tycoon is playable from start to finish: freeform, the tutorials and every scenario, with Marine Mania and Dinosaur Digs. There are still bugs. v2027.1.1 is the last Alpha and the first Beta of the **[ZT1 Launcher](#the-zt1-launcher-beta)**, both with the very same game. New versions come with the launcher from now on. Back up saves you care about, and please report anything that behaves differently from the original.


---

## Why this exists

Zoo Tycoon 1's engine has no documentation, no source, no support from Microsoft and almost nobody left who knows how it works. It was built to run one game, in 2001, and it shows its age on modern Windows.

This project rebuilds that engine in the open so the game can live on. The goals are:

1. **Faithful.** It does what the original does, measured against the original running side by side. Changing the original game is not the point.
2. **Better on today's PCs.** Any resolution, a scaled UI, sharper drawing, fixes for old crashes and bugs.
3. **Optional extras, never forced.** Everything beyond the original is a switch, and switched off you get the original's behaviour exactly.
4. **Open to everyone.** The engine, the tools and the knowledge about the original are here for anyone to use, learn from, fork and build on. The aim is that nothing about how Zoo Tycoon works stays secret sauce.
5. **Friendly to new programmers and modders.** Clear code, notes on where every rule came from, and tools that make reverse engineering and modding approachable for people who've never done it.

This is made out of love for the game. It isn't affiliated with Microsoft or Blue Fang Games.

---

## Getting it

**Get the ZT1 Launcher.** It's new and it's in beta. It downloads Zoo Tycoon and, if you want it, the ZT1 Lab, keeps them up to date and opens them.

| Where | What |
|---|---|
| **[GitHub Releases](https://github.com/AlexC1991/zt1-engine/releases)** | Every version, with its release notes |
| **[CodeRook](https://coderook.com/batty-251/zt1-engine)** | The same downloads. The launcher looks here first, then on GitHub |

| Download | What it is |
|---|---|
| **`ZT1-Launcher-Setup-<version>.exe`** (110 MB) | **Get this one (beta).** An installer, no admin prompt. It finds your Zoo Tycoon, or asks you where it is, and downloads the game (7 MB) when you press **Download Zoo Tycoon**. It never changes your Zoo Tycoon folder. |
| **`ZT1-Engine-Setup-<version>.exe`** (7 MB) | **The last Alpha.** The same game without the launcher, and what an older Alpha updates itself to. If your Alpha's Update tells you to install the game again, run this once. It won't get any newer: its main menu has a link to the launcher. |
| **`ZT1-Game-Build-<version>-win64.zip`** (7 MB) | **The last Alpha as a folder.** Unzip it anywhere and run `start.bat`. The first time, it copies your Zoo Tycoon's files in beside the engine. `start.bat` needs [Python 3](https://www.python.org/downloads/) each time it runs. It doesn't update itself. |
| **`ZT1-Lab-Setup-<version>.exe`** (620 MB) | **Not needed to play.** The ZT1 Lab by itself, and what an older Lab updates itself to. It won't get any newer either. The launcher can download the Lab for you instead. |

The other two zips, `ZT1-Game-<version>-win64.zip` and `ZT1-Lab-<version>-win64.zip`, are what the launcher downloads. You don't need to get them yourself.

The launcher checks everything it downloads before putting it in. The three Alpha downloads each have a **`.sha256`** beside them, so you can check those yourself.

**Windows says "Windows protected your PC"?** The setups aren't signed yet, so Windows doesn't know them. Click **More info**, then **Run anyway**.

### The ZT1 Launcher (beta)

| | |
|---|---|
| ![The ZT1 Launcher's Zoo Tycoon page, with the additions as round buttons and a Play button](docs/screenshots/launcher_home.jpg) | ![The ZT1 Launcher's Mods page, with each mod's picture](docs/screenshots/launcher_mods.jpg) |
| Zoo Tycoon's page: play, and switch each addition on or off | The Mods page: your own mods, and more to download |

- **The first time,** it asks new players how they'd like to play: just like the original, or with new additions picked one at a time. **Change how you play** asks again whenever you like.
- **Zoo Tycoon and ZT1 Lab downloads** show how far they've got and how long is left. You can pause them and carry on later, even after closing the launcher.
- **Updates:** it looks for new versions of the game, the Lab and itself, and you choose when they go in.
- **Mods:** switch them on and off, change their settings, add your own, and download more.
- **What's new** in every version, to read inside the launcher.
- It closes when you press Play, to save memory, or it can wait beside the clock.

**Already have an Alpha?** Just install the launcher. There's nothing to uninstall or move: it finds the Alpha in its usual place, and your zoos, settings and mods stay as they are. If you've been playing the Game Build folder, your saved zoos are there in the launcher's game too, but that folder keeps its own settings, mods and scenario progress: in the launcher you pick your settings, add your mods and win your way to the later scenarios again.

### The ZT1 Lab, if you want it

The Lab is for anyone who wants to make their own animals, buildings and maps, or to know how Zoo Tycoon and this engine actually work. **Playing does not need it, and it's big:** about 780 MB to download in the launcher, and 1.6 GB once it's in.

Get it on the launcher's **ZT1 Lab** page. **Everything it needs is inside it**: the decompiler (Ghidra) and the Java it runs on, a Python with the packages its tools use, and its knowledge base. Like the engine, it ships **none** of the game's files: it reads your own copy where it is.

You can also point it at the engine's source to edit it, and to build it if you have Visual Studio with C++. How it works: [`lab-app/README.md`](lab-app/README.md).

### What you need

- Windows 10 or 11, 64-bit
- Your own Zoo Tycoon 1, on this PC. The **base game** is enough; the Complete Collection works too.
- About 400 MB of free space for the launcher and the game. The ZT1 Lab needs about 2.4 GB more while it goes in.
- The internet to download and update. You can play without it.

**Linux / macOS:** this repository focuses on the Windows build (see the [Q & A](#q--a) and [Forks & Related Projects](#community-forks--related-projects) below). For Linux or cross-platform work, see [sharkwouter's zt1-engine](https://github.com/sharkwouter/zt1-engine), its [`openztc` branch](https://github.com/sharkwouter/zt1-engine/tree/openztc), or any of the community forks listed below.

---

## What works now

Zoo Tycoon plays from start to finish: freeform, the tutorials and every scenario. Small differences from the original are still being found and fixed. What's in:

- **Menus and screens:** the original's opening films and loading bar (from your own copy), main menu, freeform and scenario selection, credits, the in-game HUD and panels, tooltips, messages.
- **Saving and loading:** original `.zoo` imports, shared `.zoo` saves with a compatible world for the original and full engine state, engine-only `.zt1save` files, the original's file dialogs and Continue Saved Game. Zoos saved in the original carry on with the walks and jobs everyone was on, though not every last thing carries over exactly yet.
- **Building:** terraforming, paths, every fence type and gate, exhibits, scenery, foliage, rocks, buildings and shops, shelters and toys; the bulldozer and undo.
- **Animals:** adopting and selling, the original's behaviours and animations, eating, drinking, sleeping, swimming, exhibit suitability and happiness worked out as `zoo.exe` does, breeding, illness, old age.
- **Escapes and predators:** jumpers jump, climbers climb, bashers break fences. Loose meat-eaters chase guests and keepers dart and crate them. Predators hunt their prey in exhibits.
- **Guests:** arriving by the zoo's rating, needs, shops, tours, donations, thoughts, litter, fleeing.
- **Staff:** zookeepers, maintenance workers and tour guides, with hiring, firing and duties.
- **The zoo's business:** zoo rating, admissions, marketing, finances, graphs, research and conservation, freeform goals and awards, private foundation donations.
- **Scenarios and tutorials:** each scenario starts with its goals, time limit, money settings and locked items; animals and items arrive as you meet its goals, and it ends with the original's win or lose. Wins are remembered, so later scenarios open and each tutorial leads on to the next. The tutorials play step by step with the original's popups. Every scenario has been played to its end in this engine and in the original, and the differences found were fixed.
- **Sound:** music, ambience, crowds, guests, animals and buildings.

**Marine Mania** (Complete Collection) is in: tanks, marine animals, tank filters, Marine Specialists who climb in, feed and clean underwater as in the original, and scheduled animal shows with their tricks, audiences and income. **Dinosaur Digs** is in too: dinosaurs, eggs and their hatching, dinosaur scientists, escapes and DRT capture, and the expansion's tutorial. Both have been checked side by side with the original. Building, moving and removing tanks is still getting more play-testing.

### Graphics and Game Options

**Game Options** is a window with every setting, opened from the in-game disk button or the main menu. Each page is one list you scroll, with the setting under the mouse explained at its foot. To get the original's side panel back, pick Controls › Game Options › Original panel. Opened from the ZT1 Launcher, the game has no Mods or Updates page, as the launcher has those.

- **Display:** a window, borderless, or full screen at any resolution your monitor has, a frame rate limit, a frame rate display (F3), vertical sync, brightness, the graphics API (Auto, Direct3D 11, OpenGL or Vulkan) and HDR output for HDR monitors (experimental; it needs Direct3D 11). The graphics API and HDR change the next time the game starts.
- **Quality presets:** Low, Medium, High or Ultra for the day and night lighting, with an Auto-detect button. The first start picks one to suit the PC: Low on laptops and other built-in graphics, High on a graphics card.
- **Interface size:** menus and panels scaled to suit a big screen, from 0.5x up.
- **Art upscaling:** how the 2001 art looks when drawn bigger: FSR (AMD's upscaler, on the graphics card), Stylized, Sharp, Smooth or MMPX pixel-art scaling, with an Art Sharpness slider.
- **Effects:** anti-aliasing (FXAA), bloom, a tilt-shift miniature look, contrast and vibrance, a vignette and film grain. They apply to the zoo only, never the menus, and all are off unless you pick them.
- **Day and night:** an optional twelve-minute day (Gameplay › Day/night cycle) with sunrise and sunset, sun shadows in each object's real shape, and buildings, lamps, signs and fires that light up at night. Its own settings, on the Graphics page, set the shadow quality and range, the light on animals and guests, lamp light, and whether the lighting is worked out on the graphics card or the processor.
- **Game speed:** an optional button beside Pause for normal, 2x and 5x speed. While it or day and night is on, a 24-hour clock shows beside the date.
- **Accessibility:** colour-blind filters with a strength slider, and a mouse pointer up to three times the size.
- **HD art (optional mods):** zoomed in, the map's art can be drawn from much bigger HD pictures. See [Modding](#modding).

The game runs on SDL3 and draws with Direct3D 11 by default, the fastest on Windows, with every setting above; with Direct3D 11 the day and night lighting is worked out on the graphics card. OpenGL and Vulkan can be picked instead. Shader mods are written for OpenGL: with the graphics API on Auto, switching one on starts the game with OpenGL the next time.

| | |
|---|---|
| ![The zoo at night, lit by its lamps, windows, signs and carousel bulbs](docs/screenshots/night.jpg) | ![Late afternoon: long sun shadows in each object's real shape](docs/screenshots/sunset_shadows.jpg) |
| Day and night: lamps, windows, signs and bulbs light the zoo after dark, with a 24-hour clock beside the date | Sun shadows in each object's real shape, long and warm towards sunset |
| ![The Game Options window on its Gameplay page](docs/screenshots/game_options.jpg) | ![Raised walkways](docs/screenshots/walkways.jpg) |
| Game Options: every setting in one window, the engine's additions each a switch | Raised walkways, an optional extra |

### Optional extras

Each is a switch; off means the original's behaviour. The launcher asks new players about the main ones. They're on the Gameplay and Controls pages of **Game Options**. In the Alpha, the two mod switches and the infinite money cheat are on its Mods page; opened from the launcher, the cheat is on Gameplay and the mod switches aren't there, as the launcher looks after your mods. In a zoo you can also use the dev console (the \` key or F10): `features` lists them, and `set <name> on` or `set <name> off` changes one until you close the game (Game Options keeps your choice). Among them:

| In Game Options | Console name | To begin with | What it does |
|---|---|---|---|
| All items unlocked | `allunlocked` | on | every item available in freeform from day one |
| Fence / Path drag modes | `fencemodes`, `pathmodes` | on | fence and path drags that can bend; Tab cycles the shape |
| Raised walkways | `elevatedpaths` | on | raised walkways and stairs, from the original's path art |
| Staff keep to paths, Smooth walking | `staffpaths`, `smoothroutes` | on | staff keep to paths; walkers take straighter routes |
| Map hints | `maptooltips` | on | hints over the map, not only on buttons |
| Mouse wheel zoom | `wheelzoom` | on | the mouse wheel zooms the map |
| Extra hotkeys | `hotkeys` | on | Esc puts the bulldozer away, Ctrl+Z undoes, Q and E turn what you're placing, F11 switches full screen |
| Drag any window, Windows move aside | `dragwindows`, `smartstack` | on | drag a window by its title once you've opened its small gold lock; windows step aside instead of covering each other |
| Tank edge clipping, Tank ground restored | `tankclip`, `tankgroundback` | on | tank animals cut off at the glass; the ground put back when a tank goes |
| Full exhibit advice | `suitabilityadvice` | on | while an exhibit is less suitable than its animals want, their recommendations name each thing holding it back |
| Show status lines | `showstatus` | on | the Show Script window says why a show can't start yet, or what it's doing |
| Custom maps | `custommaps` | on | freeform maps made in the Lab |
| Load mods, Mod Menu button | `mods`, `modmenu` | on | load mods; the Mod Menu |
| Day/night cycle | `daynight` | off | the day and night cycle and its lighting |
| Game speed | `fastforward` | off | the 2x and 5x speed button, with the 24-hour clock |
| Themed celebrations | `celebrations` | off | New Year, Valentine's Day, the zoo's birthday, Halloween and Christmas in the zoo |
| No fences on paths | `nofenceonpath` | off | fences and tank walls can't be built across a path |
| Cheat: infinite money | `infinitemoney` | off | buy anything, whatever your cash |

---

## Modding

Mods use the game's own kind of files. A mod is a folder in your mods folder with a `mod.json` (`id`, `name`, `author`, `version`, `about`, `replaces`) and `.ztd` archives holding files under their game paths. They take the place of the originals while switched on, the same way the original game's own patches work. The full guide is [docs/MODDING.md](docs/MODDING.md).

- **The ZT1 Launcher's Mods page** is where your mods are if you play from the launcher: your own, and everything in the **mod repository**, with their pictures. Switch them on and off, change their settings, update them or download more. Close the game first: mods can't be changed while it's open.
- **The Mod Menu** does the same inside the game, in the Alpha.
- **The mod repository** holds mods other players have uploaded, checked (the rules and a virus scan) and ready to download. Big mods come in parts, so a dropped connection only costs one part.
- **Old Zoo Tycoon downloads** (`.ztd` files from fan sites) can be added too: **Add a mod** on the launcher's Mods page, or in the Mod Menu.
- **Mods can have settings**, shown with the mod on the launcher's Mods page, or in Game Options › Mods in the Alpha.
- **Shader mods** bring their own looks: art shaders for the map's art and screen shaders for the whole picture. The bundled **Toon** mod is one.
- **HD art mods** replace the map's art with pictures four times the size, used when you zoom in. There are three, one each for Zoo Tycoon, Marine Mania and Dinosaur Digs, all in the repository. They're big, so you can take only the parts you want. Their art is the game's own, enlarged on the author's PC by Real-ESRGAN, an open-source upscaler; that's why they carry the AI tag. Their pictures are kept compressed on the graphics card, which takes a quarter of the memory. In the Alpha, each one's **Graphics card memory** setting (Game Options › Mods) can change that; the launcher doesn't have this setting yet.
- **The ZT1 Lab** makes mods without code: new animals from your own art, buildings, scenery, fences, staff and guest looks, freeform maps, theme packs and HD art, then checks and uploads them to the repository. Uploading needs a CodeRook account; downloading doesn't.

| | |
|---|---|
| ![The Mod Menu with a freeform map mod picked: its picture, details and size](docs/screenshots/mod_menu.jpg) | ![The mod repository in the Mod Menu, with each mod's picture](docs/screenshots/mod_repository.jpg) |
| The Mod Menu: your mods with their pictures and sizes, sorting, and the mods folder on any drive | The mod repository: checked mods to download in the game |
| ![HD art: giraffe, dolphin, grizzly bear and cheetah before and after](docs/screenshots/hd_art.jpg) | ![The ZT1 Lab making a new animal: its pictures and values](docs/screenshots/lab_animal_maker.jpg) |
| HD art mods: the game's own art at four times the detail | The ZT1 Lab: a new animal made from your own art, with its values |

---

## Tools for contributors: the ZT1 Lab, and AI agents

**The ZT1 Lab** (`lab-app/`) is the workbench this engine is built with, and it's yours to use too. Get it from the ZT1 Launcher, or run it from this repository. It's a desktop app that puts everything in one place:
- the original's code, through Ghidra;
- the game's files;
- our engine's code, with a build button;
- a test zoo where you can step through the engine's logic live;
- the original game, on its own for recording what it does, or side by side with ours on the same zoo.

The **ZT1 Launcher**'s source is here as well, in `launcher-app/`.

The Lab's **Explore** view answers "where is X in the original, and do we have it yet?". See [lab-app/README.md](lab-app/README.md).

<img src="docs/screenshots/lab_test_zoo.jpg" alt="The ZT1 Lab's Test Zoo: a custom animal in its exhibit, with the Inspector showing its needs live" width="720">

*The Test Zoo: the engine running inside the Lab, here with a custom animal, its needs shown live in the Inspector.*

<img src="docs/screenshots/lab_side_by_side.jpg" alt="The ZT1 Lab's Play Game view: this engine on the left and the original Zoo Tycoon on the right, playing the same zoo" width="720">

*Side by side: this engine (left) and the original (right) playing the same saved zoo at the same time. Both keep running whichever one you use. You need your own copy of Zoo Tycoon for this.*

**Use it with your own AI agent.** The Lab comes with an [MCP](https://modelcontextprotocol.io) server (`lab-app/mcp/server.js`), so any agent that speaks MCP can drive the Lab: Claude Code, Codex, Cursor, VS Code / Copilot, Gemini CLI, and others. That covers searching the original's functions, reading their code, editing and building the engine, placing things in the test zoo and reading what happened.
- It runs on your own PC only (it talks to the Lab on 127.0.0.1).
- Everything it does happens visibly in the Lab's window.

Claude Code picks it up from this repo's `.mcp.json` by itself. Other agents need one entry in their MCP settings:

```json
{ "mcpServers": { "zt1-lab": { "command": "node", "args": ["lab-app/mcp/server.js"] } } }
```

(Use the full path to `server.js` if your agent doesn't start in the repo's folder.) Start the Lab first, with `lab-app/ZT1 Lab.cmd`. That needs [Node.js](https://nodejs.org/) and the engine built: see [CONTRIBUTING.md](CONTRIBUTING.md).

Using an agent is entirely optional. Everything it can do, you can do by hand in the Lab.

---

## Contributing

**Everyone is welcome:** players reporting bugs, modders, and programmers of any level. See **[CONTRIBUTING.md](CONTRIBUTING.md)** for how to build, how the code is laid out, and the one big rule: *the original game is the spec*.

The most useful thing anyone can do is report a difference from the original: what you did, what the original does, what the engine does, with screenshots or a saved zoo.

You're also free to fork it and take it your own way. That's what open source is for.

---

## Roadmap

1. **The ZT1 Launcher (beta):** one place to get, update and open the game and the ZT1 Lab, and to look after your mods. It's out now, and what's left is fixing what you find in it.
2. **Zoo Tycoon, one to one with the original.** It plays from start to finish. What's left: more long play-tests, and reading the parts of `zoo.exe` I haven't compared with this engine yet.
3. **Marine Mania and Dinosaur Digs:** everything is in and checked side by side with the original. What's left is more play-testing of tanks: removing them, moving them and digging around them.
4. **The original's `.zoo` saves:** loading the original's zoos, and saving zoos the original can open, both work. What's left is making everyone carry on exactly with what they were doing when you saved.
5. **Graphics for today's PCs, always optional:** quality presets, Direct3D 11, OpenGL and Vulkan, and lighting on the graphics card are in; HDR output is experimental. Next: more of what a modern game's graphics page offers, such as smoother zoomed-out art and ambient occlusion, each one a switch that's off unless you pick it.

Done: scenarios and tutorials, the Game Options window, the Mod Menu and the mod repository.

---

## How it's made (and AI)

The original's rules are recovered by reading `zoo.exe`'s machine code (in Ghidra) and by watching the original run side by side with this engine. That's slow, detailed work. AI tools are part of the toolset alongside Ghidra and the ZT1 Lab, above all for reading and decoding the original binary, and as a coding assistant.

- **There's no AI-generated content in the game.** No AI art, audio or text: everything you see and hear comes from your own copy of Zoo Tycoon. The optional HD art mods are separate downloads; their pictures are the game's own art enlarged by an open-source upscaler, not made by an image generator.
- **Every rule is traceable.** The code comments cite the address in `zoo.exe` each rule was copied from, or say it was measured from the original, or mark it as our own. Anyone can check the work.

For a one-person project, that's what makes an engine like this possible. You're free to contribute with whatever tools you like, or to fork and do it your way.

---

## Q & A

### Playing

**Do I need to own Zoo Tycoon?**
Yes. The engine ships none of the game's art, sound or files. It reads them from your own copy, so keep Zoo Tycoon on your PC.

**Is the base game enough, or do I need the Complete Collection?**
The base game is enough. The Complete Collection adds Marine Mania's animals, tanks and shows, along with Dinosaur Digs animals, eggs and DRT capture.

**Which download do I want?**
`ZT1-Launcher-Setup`. It needs no admin rights, finds your Zoo Tycoon by itself, downloads the game and brings every new version. `ZT1-Engine-Setup` is the same game without the launcher, and the last Alpha.

**I already have an Alpha. What happens to my zoos, settings and mods?**
They stay where they are, and the launcher uses them. You don't need to uninstall the Alpha: the launcher finds it and takes its place at the next update. The Game Build folder is different: only your saved zoos carry over from it. Taking the launcher off later leaves the game, your zoos, settings and mods.

**Where are my saved zoos?**
In `Documents\zt1-engine\Saved Games`. Settings, mods and scenario progress are in `%LocalAppData%\zt1-engine` (the Game Build keeps its own in its folder).

**Will it change my Zoo Tycoon install?**
No. The game reads your Zoo Tycoon where it is and never writes to that folder. Only the Game Build copies the files it needs, into its own folder.

**Will it run well on my PC?**
It's made for Windows 10 and 11 on ordinary PCs. The extras that ask the most of a PC (effects, day and night, HD art) are off unless you switch them on, and each setting in Game Options says what it does. The HD art mods are the heaviest: they need more memory, though their pictures are kept compressed on the graphics card to keep that down.

**Can I load my old saves, or play scenarios?**
Original `.zoo` saves can be imported. New shared `.zoo` saves contain a compatible stock world for the original game and the full engine state in the same file; engine-only `.zt1save` files remain available. Not every last thing carries over exactly yet. Scenarios play with their goals, unlocks, winning and losing, and the tutorials step by step. Resaving in the original removes engine-only data from that copy, so keep a separate engine copy and older backups.

**Something behaves differently from the original. Where do I report it?**
Open an issue. Say what you did, what the original does and what the engine does. A screenshot or a saved zoo helps a lot. These reports are the most useful thing anyone can send me.

---

### Linux, macOS, forks and pull requests

**Is there a Linux or macOS version?**
Not from me. I'm putting all my effort into the Windows build until it's fully built out, and I have no plans for a Linux or macOS one. Other people are working on those, and they're listed in [Community Forks & Related Projects](#community-forks--related-projects) below.

**Do you accept pull requests?**
Yes, for things like bug fixes, accuracy fixes where you can point to `zoo.exe` or a measurement, formula checks and docs. Please keep each one small and focused.

**Then why won't you merge a Linux or macOS port, or another big piece of work?**
It's not a question of quality. If I merge a big piece of work and the person who wrote it later moves on, I'm left maintaining code I didn't write and often can't test. That's too much for a one-person project. So for anything large, please fork the repo and keep it as your own project. You stay in charge of it and nothing depends on me.

**What happens if I fork it?**
That's welcome, and the MIT license allows it. If you tell me about your fork, I'll add it to the list below and send people your way. It doesn't matter what system it runs on or how many forks there end up being. If there are five Mac builds, I'll list all five.

**Is there a Discord or chat server?**
No. I don't want to host or moderate one, because then the project would depend on me being around to run it. Everything happens in the open here, in issues and pull requests.

---

### Reverse engineering and modding

**How do I share what I find in `zoo.exe`? Do I have to use the ZT1 Lab?**
No. You can stay in Ghidra and your own workflow. The shared knowledge base is a plain web service. You pull from it and send to it over HTTPS, with no account and no token. The ZT1 Lab can do it for you: switch on **Sharing** at the top of its window. Nothing requires the Lab, though. If you'd rather not touch it, open an issue with what you found and I'll add it. The details are in [`re/cloud/README.md`](re/cloud/README.md).

**Why does the knowledge base care which `zoo.exe` I have?**
Every finding in it is an address, and an address is only true of one exact file. The base is for one build of `zoo.exe`, the Complete Collection's: 2,449,432 bytes, SHA-256 starting `61fcc6d1`. It refuses contributions from any other file, because the addresses would land on the wrong functions and spoil it for everyone. Check your own file's size and hash first. If they match, your findings can go straight in.

**I have findings from a different build, such as the Mac version. Are they useless?**
No. Addresses from another build can't go in as they are, but class and struct names are stored by name, not by address. Those can be matched up to this build and are very welcome. Open an issue and tell me what you have.

**Can I trust what's in the knowledge base?**
Treat it as checked work, not as gospel. A new finding stays provisional until I've reviewed it. Observations of what ran in which situation are published straight away and marked unverified. Every rule in the engine cites the address or measurement it came from, so you can check it yourself.

**Can I make mods?**
Yes, and you don't need to write code: the ZT1 Lab makes animals, buildings, maps and more from your own art. There's more in [Modding](#modding) above.

---

### The project

**Is AI used to make the game?**
Nothing in the game is AI-generated: no art, audio or text. Everything you see and hear comes from your own copy of Zoo Tycoon. The optional HD art mods, which you download separately, are the game's own art enlarged by Real-ESRGAN, an open-source upscaler. AI tools are part of how the engine is built, mainly for reading and decoding `zoo.exe` alongside Ghidra, and as a coding assistant. Every rule still cites where it came from, so the work can be checked. You're free to use whatever tools you like when you contribute.

**Is this affiliated with Microsoft or Blue Fang?**
No. It's a hobby project made out of love for the game.

---

## Community Forks & Related Projects

Building your own fork, or something related to Zoo Tycoon, on any system? Open an issue with a link and a line about what it is, and I'll add it here.

| Project | System | What it is |
|---|---|---|
| [sharkwouter/zt1-engine](https://github.com/sharkwouter/zt1-engine) | Linux | The original zt1-engine by Wouter Wijsman, which this project grew from |
| [sharkwouter/zt1-engine, `openztc` branch](https://github.com/sharkwouter/zt1-engine/tree/openztc) | Cross-platform | A separate cross-platform line, developed independently |
| [StevenGann/zt1-engine, `linux-port`](https://github.com/StevenGann/zt1-engine/tree/linux-port) | Linux | A Linux port of this engine |
| [RustyZoo](https://github.com/RustyZoo/RustyZoo) | Windows, macOS, Linux | A separate reimplementation written from scratch in Rust (GPL-3.0), loading your own game's data |
| [dekkaaa9/zoo-tycoon-port](https://github.com/dekkaaa9/zoo-tycoon-port) | Windows, macOS, Linux, Android | A fork of RustyZoo with an Android port (GPL-3.0) |
| [PilzBros/ZooTycoonWebsite](https://github.com/PilzBros/ZooTycoonWebsite) | Web | The old Microsoft Zoo Tycoon websites and forums from the 2000s, rebuilt from Internet Archive captures ([zootycoon.pilzbros.com](https://zootycoon.pilzbros.com)) |

---

## Credits

- **[Wouter (sharkwouter) Wijsman](https://github.com/sharkwouter)** started zt1-engine. This project grew from his work, and he continues the Linux side in [his repository](https://github.com/sharkwouter/zt1-engine).
- **batty251** (AlexC1991 on GitHub): the Windows engine, reverse engineering and maintenance.
- **Everyone who contributes, tests and reports bugs.**
- Zoo Tycoon was made by Blue Fang Games and published by Microsoft. This project isn't affiliated with either.

The game's icon is from [a picture by Magda Ehlers on Pexels](https://www.pexels.com/photo/zebra-s-eye-760958/).

## License

MIT: see [LICENSE.txt](LICENSE.txt). Third-party work (SDL3, SDL3_image, SDL3_mixer, SDL3_ttf, FreeType, pe-resource-loader, libzip, zlib, Dear ImGui, AMD FidelityFX FSR, MMPX, the Aileron font, and Electron for the launcher and the Lab) keeps its own licenses: see [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).
