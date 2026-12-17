# Steam Deck and Linux

[← Back to the main page](../README.md)

> [!NOTE]
> The port is a Windows program. On a Steam Deck or a Linux PC it runs through **Proton**, Steam's compatibility layer. One player has reported it working well on a Steam Deck with Proton Experimental. We haven't tested it ourselves, so please [tell us](https://github.com/KaikoClanworth1/buffy-chaos-bleeds-pc/issues/8) how it goes.

**Set up (Desktop Mode):**

1. Download the latest zip from [Releases](https://github.com/KaikoClanworth1/buffy-chaos-bleeds-pc/releases/latest) and unzip it, for example into `~/Games/Buffy-PC`. Copy your `.iso` onto the Deck or its SD card.
2. In Steam: **Games → Add a Non-Steam Game to My Library → Browse**. Set the file type to **All Files** and choose `Buffy Launcher.exe`.
3. In that entry's **Properties → Compatibility**, tick **Force the use of a specific Steam Play compatibility tool** and pick **Proton Experimental** (or the newest Proton).
4. Start it from Steam and use the **Install** tab as on Windows. In the file dialogs your Linux files are on drive **Z:**, for example `Z:\home\deck\Games`. **Download FFmpeg** works there too, and fetches the Windows build, which runs under Proton.

**Play in Game Mode:** add the game folder's `buffy_chaos_bleeds.exe` as another non-Steam game and force Proton on it the same way. It starts straight into the game. On a Deck, the first run is fullscreen at 1280 × 720. You can also keep using the launcher entry and press **Play** (use the trackpad or touchscreen).

**Tips:**

- **A mess of files after unzipping?** Zips up to v1.0.3 unpacked badly on Linux. v1.1.0 fixes that.
- **Controls:** the Deck's controls act as an Xbox controller. The launcher's **Controls** tab sets the keyboard and mouse.
- **Renderer:** the default, **Vulkan**, goes straight to the Linux graphics driver through Proton. **Direct3D 11** goes through Proton's translation to Vulkan (DXVK). If one misbehaves, try the other in the launcher's **Settings**.
- **No movies:** the cutscene movies play through Windows Media Foundation, which depends on the Proton version. If they're skipped, try **Proton Experimental**.
- **Updates** work under Proton: the launcher unpacks them itself, without Windows' `tar.exe`, which Proton doesn't have.
