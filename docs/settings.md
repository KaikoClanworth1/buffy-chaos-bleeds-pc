# Settings, controls and graphics

[← Back to the main page](../README.md)

## Settings

You can change these in the launcher's **Settings** tab. In the game, **Options → PC Settings** has Resolution, VSync, Display, FPS Limit, Overlay (off, FPS or debug) and Language (used from the next start). Everything is saved in `buffy_settings.ini` beside the exe.

| Setting | What it does |
|---|---|
| **Windowed / Borderless / Fullscreen** | Borderless is a window covering the monitor. Fullscreen switches the monitor to the game's resolution at the best refresh rate it has for it, and puts the desktop back when you Alt+Tab away. |
| **Resolution** | 1920×1080 is the default. 1280×720, 2560×1440 and 3840×2160 are also 16:9. The original 4:3 sizes are 640×480, 1280×960, 1920×1440 and 2560×1920. Menus and movies stay 4:3, with bars at the sides. |
| **VSync** | Waits for the monitor's refresh, so the picture doesn't tear. |
| **Renderer** | **Vulkan (recommended)** or **Direct3D 11**. See [Graphics](settings.md#graphics-vulkan-and-direct3d-11). |
| **FPS limit** | 30, 60 (the default), 90, 120, 144, 165, 240 or 360. Up to 60 the game itself runs at the limit, keeping its own speed. Above 60 the game runs at 60, as it was made to (some of it counts frames: above 60 you could get stuck, for example climbing through the cemetery window), and the frames in between are drawn smoothly from the game's frames, evenly spaced: 120 at 144 or 165, 240 at 240 or 360. With Vulkan those frames are drawn on a thread of their own, so they don't slow the game. The picture shown is then one game frame (about 17 ms) behind. With VSync on, the frame rate also stops at your monitor's refresh rate. |
| **Show FPS counter** | A small frame-rate counter in the top-left corner. |
| **Debug overlay** | A panel in the top-left corner with the frame rate, average and worst frame time, a graph of recent frame times, the renderer in use, the resolution and VSync, and your graphics card. |
| **Widescreen: the original 4:3 view zoomed** | Off by default: widescreen shows the full 16:9 view. Tick it to fill the screen with the original side-to-side view instead, with the top and bottom trimmed. |
| **Frame interpolation** *(experimental)* | Draws a frame in between at a 60 FPS limit. Above 60 the frames in between are always drawn. |
| **Preload game data** | On by default. Reads the game's files ahead of time, so play doesn't hitch on a slow disk. |
| **Skip the intro movies** | Goes straight to the title screen. |
| **Language** | English, French, German or Spanish: the game's text, menus and logo, all from the European release's own translations. Takes effect the next time the game starts. The North American release has English only, so the setting is greyed out for it. |
| **Invert camera left / right** | Flips the right stick's horizontal direction. |

<p align="center"><img src="screenshots/launcher-settings.png" alt="Launcher Settings tab" width="60%"></p>

---

## Controls

Up to **four** XInput controllers work, in any USB or wireless slot. The first controller is player 1, and so is the keyboard. The next controller is player 2, and so on. Each player's pad gets its own rumble.

The keys below are the defaults. You can change any of them, give an action a second key, and set mouse look and its speed on the launcher's **Controls** tab.

<p align="center"><img src="screenshots/launcher-controls.png" alt="Launcher Controls tab" width="60%"></p>

| Xbox button | Controller | Keyboard |
|---|---|---|
| Start | Start | `Enter` |
| Back | Back | `Esc` |
| A / B / X / Y | A / B / X / Y | `Space` / `Backspace` / `E` / `Q` |
| Black / White | LB / RB | `Z` / `C` |
| Left / right trigger | LT / RT | `Left Shift` / `F` |
| Left stick (move) | Left stick | `W` `A` `S` `D` |
| Right stick (camera) | Right stick | `I` `J` `K` `L` |
| D-pad | D-pad | Arrow keys |

**While playing:**

- `F11` or `Alt+Enter` switches between windowed and fullscreen (borderless or fullscreen, whichever you last picked).
- Closing the window quits the game.
- The window title shows the frame rate.

---

## Graphics: Vulkan and Direct3D 11

The game was written for the Xbox's Direct3D 8. The port's **native renderer** takes each of the game's draw calls and draws it on your graphics card, at your resolution. It can do that through two graphics APIs, and you choose which under **Settings → Renderer**:

| Renderer | When to use it |
|---|---|
| **Vulkan** *(the default)* | Recommended. In testing it matched Direct3D 11's speed (a steady 60 fps, about 120 fps uncapped). Under Proton it talks to the Linux graphics driver directly, and it's what the Android version uses. |
| **Direct3D 11** | If Vulkan doesn't start, looks wrong or runs badly on your PC. The game also switches to it on its own when the graphics driver has no Vulkan 1.3. |

```mermaid
flowchart LR
    G[The game's Direct3D 8 calls] --> N[Native renderer]
    N --> L[GPU layer]
    L -->|default| V[Vulkan 1.3]
    L --> D[Direct3D 11]
    V --> C[Your graphics card]
    D --> C
```

- **Which one is running:** turn on **Debug overlay** in Settings. Its **RENDERER** line says Vulkan or Direct3D 11. `buffy_log.txt` says so too, and says why if Vulkan wasn't available.
- **Shaders:** the game's shaders are compiled for each API the first time they're needed and kept in `ShaderCache\`. The release ships the common ones, so a new install doesn't stutter. Deleting the folder is safe; it fills again as you play.
- **Everything works on both:** frame interpolation, split screen and two-window co-op, texture packs, the FPS counter, the debug overlay, screenshots and bug reports.
- **No Xbox GPU is emulated, and no Xbox Direct3D library runs.** Since 1.1.0 the port answers the game's Direct3D 8 calls itself and draws with your graphics card, so there is no Xbox graphics chip, command buffer or display timing left.
- **More memory.** The game's two memory pools are 208 MB together (44 MB on the Xbox), and your PC only gives what the game uses.
- The old **Emulated Xbox GPU** renderer is gone; a setting that still names it starts Vulkan.
- **Tested so far** on NVIDIA. If you play on AMD, Intel or a Steam Deck, a report of how Vulkan runs is very welcome.
