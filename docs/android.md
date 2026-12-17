# Android

[← Back to the main page](../README.md)

> [!NOTE]
> **New in v1.0.0.** Tested on a Samsung Galaxy Z Fold7 (Snapdragon 8 Elite, Adreno 830), on both screens, at 60 fps. Other phones should work if they meet the list below. Please [report](https://github.com/KaikoClanworth1/buffy-chaos-bleeds-pc/issues) how yours does.

**You need:** a 64-bit ARM phone or tablet with **Android 13** or later and **Vulkan 1.3**, about 2 GB free, and a disc image of the **European (PAL)** Xbox release. The North American release isn't supported on Android yet. The installer tells you if your image is a release it can't play.

**Set up:**

1. Download **Buffy-Chaos-Bleeds-Android-v1.0.3.apk** from [the v1.0.3 release](https://github.com/KaikoClanworth1/buffy-chaos-bleeds-pc/releases/tag/v1.0.3) (the newest for Android) and install it. Android asks you to allow installing apps from your browser or file manager first.
2. Copy your `.iso` or `.xiso` to the phone.
3. Open the app and allow **All files access** when it asks. The game lives in `games/Buffy Chaos Bleeds` on the phone's storage, laid out like the PC game folder, so you can copy saves and mods between the two.
4. On the **Install** tab, pick your disc image and wait for it to unpack. Then press **Play**.

**The app's launcher** mirrors the PC one: **Play**, **Settings** (resolution, VSync, widescreen view, language, story co-op, graphics driver), **Controls**, **Mods**, **Textures**, **Saves** (back up, restore, share) and **Install**. It can also put a home-screen shortcut with the game's logo.

**Controls:**

- **Touch:** an on-screen controller drawn over the game. The move stick starts where your thumb lands on the left, with the d-pad above it. A, B, X and Y sit on the right, and dragging anywhere else on the right half moves the camera. **EDIT** at the top of the screen (or **Edit the layout** on the **Controls** tab) lets you drag and resize each group of buttons over the running game. There are also settings for size, opacity, camera speed and vibration, and you can turn the touch controls off.
- **Controllers:** Bluetooth and USB controllers work as an Xbox controller and hide the touch controls while you use them.
- **Back gesture:** opens the game's pause menu (Start).

**Graphics drivers:** under **Settings → Graphics driver** you can load a custom Vulkan driver package (a `.zip` with a `meta.json`, the kind other emulators use), such as Qualcomm's own or Mesa Turnip. If a driver can't start the game, the game uses the phone's own driver instead and the launcher says why. This release was tested with the phone's own driver. The Turnip builds tried on the Fold7 didn't work.

**Movies:** the phone plays the same converted movies as the PC (H.264 `.mp4`, decoded by the phone's hardware), but it can't convert the disc's own. Copy the `Movies` folder from a PC install into `games/Buffy Chaos Bleeds` on the phone. Without it, the game skips the movies and the story goes on. The **Install** tab says how many it found.

**Texture packs** work as on the PC: the **Textures** tab switches loading and dumping, and the packs live in `games/Buffy Chaos Bleeds/textures_replacement`. A pack made on the PC copies straight over, since the names and pixels match.

**Not on Android yet:** the North American release and the FPS counter.
