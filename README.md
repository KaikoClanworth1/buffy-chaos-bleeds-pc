<p align="center">
  <img src="docs/images/logo.png" alt="Buffy the Vampire Slayer: Chaos Bleeds" width="480">
</p>

<h1 align="center">Buffy the Vampire Slayer: Chaos Bleeds — PC Port</h1>

<p align="center">
  The 2003 Xbox game, running natively on Windows and Android. Not an emulator.<br>
  <b>By KaikoClanworth</b>
</p>

<p align="center">
  <img src="docs/screenshots/hero.jpg" alt="Willow between a vampire and a security guard in the Sunnydale mall" width="100%">
</p>

> [!IMPORTANT]
> **There is no game in this repository.** You need your **own copy** of *Chaos Bleeds* for the original **Xbox**, the European (PAL) or the North American (NTSC) release, as a disc image (`.iso` or `.xiso`). The launcher installs the game from it.

> [!TIP]
> **[Download the latest version](../../releases/latest)**, for Windows. On a phone or tablet? See [Android](docs/android.md).

<p align="center">
  <a href="https://recomplauncher.com/game/buffy-chaos-bleeds-pc"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>
</p>

---

## Pictures

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/quarry.jpg" alt="Faith knocked down by two enemies in the quarry"><br><sub><b>The quarry</b>, in widescreen at 1080p</sub></td>
    <td width="50%"><img src="docs/screenshots/zoo.jpg" alt="Buffy fighting by the gate at the zoo"><br><sub><b>The zoo</b>, at night</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/main-menu.jpg" alt="The main menu"><br><sub><b>The main menu</b>, the game's own spell book</sub></td>
    <td><img src="docs/screenshots/castle.jpg" alt="Buffy in a castle courtyard with a fire burning"><br><sub><b>The castle courtyard</b></sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/multiplayer.jpg" alt="A multiplayer match"><br><sub><b>Multiplayer</b>, with up to four controllers</sub></td>
    <td><img src="docs/screenshots/coop-split.jpg" alt="Story co-op on a split screen"><br><sub><b>Story co-op</b>, on a split screen or in two windows</sub></td>
  </tr>
</table>

All pictures are of this port running.

---

## Install in 3 steps

1. **[Download](../../releases/latest) and unzip.** Put the folder anywhere you like.
2. **Open `Buffy Launcher.exe`.** On the **Install** tab, choose your own disc image and an empty folder for the game.
3. **Press Install, then Play.**

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/launcher-install.png" alt="The launcher's Install tab: your disc image, where to put the game, the movies"></td>
    <td width="50%"><img src="docs/screenshots/launcher-play.png" alt="The launcher's Play tab: Play, Report a problem, Suggest an idea, My reports and updates"></td>
  </tr>
</table>

Your disc image is only read, never changed. Installing takes about 4 minutes. Leave **Convert the game's movies** ticked to keep the cutscene movies: if the launcher needs FFmpeg for that, it offers to download it.

**You need**

- Your own *Chaos Bleeds* **Xbox** disc image, **European (PAL)** or **North American (NTSC)**. The PS2 and GameCube versions won't work.
- Windows 10 or 11, 64-bit.
- A graphics card with Vulkan 1.3 or Direct3D 11. The game picks the right one.
- About 4 GB of free space.

---

## What works today

- ✅ **The game starts and plays**: all twelve story chapters, the menus, movies, saves and multiplayer.
- ✅ **Sharp picture**: 720p to 4K in widescreen, or the original 4:3 sizes. Menus and movies keep their 4:3 shape.
- ✅ **Smooth**: 60 fps, or frames in between up to 240 on a fast monitor, without changing how the game plays.
- ✅ **Vulkan and Direct3D 11**. The port draws the game with your graphics card directly: no Xbox hardware is emulated.
- ✅ **Up to four players**, with Xbox-style controllers. Player 1 can also use the keyboard and mouse, and every key can be changed.
- ✅ **Story co-op** *(experimental)*: a second player joins the campaign, on a split screen or in their own window.
- ✅ **Mods** with a checkbox: new playable characters, outfits, unlocks. They never change the game's files.
- ✅ **Texture packs**: save the game's textures and load your own, as in Dolphin and PCSX2.
- ✅ **PC options in the game's own menu**: *Options → PC Settings*, and *Exit* on the main menu.
- ✅ **English, French, German and Spanish** (European release).
- ✅ **A launcher** that installs, sets up and updates the game, and backs up your saves.
- ✅ **In [RecompLauncher](https://recomplauncher.com/game/buffy-chaos-bleeds-pc)**: one-click setup, settings on the game's page, save backups and **achievements**.

**Updates.** When a newer version is out, the launcher says so. Nothing is replaced until you press **Update**, and your saves, settings and own mods are kept.

**Not finished yet.** In story co-op, some players find that controller 1 moves both characters ([issue 9](../../issues/9)), and only the first mission has been played through. Nobody has told us yet how it runs on AMD or Intel graphics.

---

## Controls

Controllers work as on the Xbox, with the buttons in the same places. On the keyboard:

| Xbox pad | Controller | Keyboard |
|---|---|---|
| **A** / **B** | A / B | Space / Backspace |
| **X** / **Y** | X / Y | E / Q |
| **Black** / **White** | LB / RB | Z / C |
| **Left trigger** / **Right trigger** | LT / RT | Left Shift / F |
| **Left stick** (move) | Left stick | W A S D |
| **Right stick** (camera) | Right stick | I J K L |
| **D-pad** | D-pad | Arrow keys |
| **Start** / **Back** | Start / Back | Enter / Escape |

| Key | What it does |
|---|---|
| **F11** or **Alt+Enter** | Full screen / window |
| **F4**, or click the **left stick** | Save a picture and a report of what is happening |

Keys and mouse look are set on the launcher's **Controls** tab. [More about settings and controls](docs/settings.md)

---

## Something wrong?

1. **In the game**, press **F4** or click the left stick when it happens. That saves a picture and what the game was doing.
2. **In the launcher**, on the **Play** tab, press **Report a problem**. Say what happened and press **Send report**.
3. Look under **My reports** later: answers and questions appear there.

**Suggest an idea** works the same way. Nothing is sent before you press Send, and the form says what goes along. Your saves are never sent, and your Windows user name is taken out.

Would you rather do it by hand? **Save as a zip** makes one file that you can attach to an [issue](../../issues/new). [What a report holds, and common problems](docs/help.md)

---

## Guides

| | |
|---|---|
| <a name="android"></a>📱 **[Android](docs/android.md)** | Install it on a phone or tablet, touch controls, controllers |
| <a name="mods-what-each-one-does"></a>🧛 **[Mods](docs/mods.md#what-each-mod-does)** | What each mod does, and how to make one |
| <a name="texture-packs"></a>🎨 **[Texture packs](docs/mods.md#texture-packs)** | Make, share and load them |
| <a name="story-co-op-guide"></a>👥 **[Story co-op](docs/mods.md#story-co-op-guide)** | Join, change character, split screen or two windows |
| <a name="settings"></a>⚙️ **[Settings, controls and graphics](docs/settings.md)** | What every setting does, Vulkan or Direct3D 11 |
| <a name="steam-deck-and-linux-proton"></a>🎮 **[Steam Deck and Linux](docs/steam-deck.md)** | Running it through Proton |
| <a name="troubleshooting"></a>🩹 **[Help](docs/help.md)** | Common problems, reports, saves and updates |
| <a name="building-from-source"></a>🔧 **[Building from source](docs/building.md)** | For developers |

---

## Support the project

The port and every update are free and stay free. Supporting is optional and unlocks nothing: everyone gets the same port.

[Patreon](https://www.patreon.com/c/KaikoClanworth) · [Ko-fi](https://ko-fi.com/kaikoclanworth) · [PayPal](https://www.paypal.com/donate/?hosted_button_id=MS4C2WC38N3W2)

---

## Credits

- **KaikoClanworth**: project lead, direction and testing.
- **[Claude Code](https://claude.com/claude-code)** (Anthropic's AI coding assistant) wrote most of the port's code, tools and docs.
- **[xboxrecomp](https://github.com/sp00nznet/xboxrecomp)** by sp00nznet: the recompiler and Xbox runtime the port is built on.
- **[Recomp Achievements](https://github.com/elripalda/RecompAchievements)** by Ripalda, for achievements in RecompLauncher.
- **[glslang](https://github.com/KhronosGroup/glslang)** and **[Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers)** by the Khronos Group, **[volk](https://github.com/zeux/volk)** by Arseny Kapoulkine and the **[Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator)** by AMD, for Vulkan. **[Capstone](https://www.capstone-engine.org/)** for disassembly and **[FFmpeg](https://ffmpeg.org/)** for the movies (downloaded separately, not bundled).
- **Eurocom** and **Vivendi Universal Games** made and published the original game.

More in [CONTRIBUTORS.md](CONTRIBUTORS.md).

## Legal

This is an unofficial fan project, not affiliated with or endorsed by 20th Century Studios, Vivendi Universal Games, Eurocom or Microsoft. *Buffy the Vampire Slayer*, *Chaos Bleeds* and all related names and characters belong to their owners.

No disc image, game data or game code is in this repository, original or translated. The programs in the [releases](../../releases) contain the game's code, translated for Windows and Android, and none of the disc's pictures, sounds, movies or other data; they do not run without your own disc image. The logo and pictures above identify the game and show the port running; what they show belongs to the game's owners.

The parts the port is built on keep their own licences: see [xboxrecomp/LICENSE](xboxrecomp/LICENSE), [xboxrecomp/NOTICE](xboxrecomp/NOTICE), the folders in `xboxrecomp/third_party` and [port/third_party/rl_achievements](port/third_party/rl_achievements/LICENSE).
