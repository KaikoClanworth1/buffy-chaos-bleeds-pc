# Help

[← Back to the main page](../README.md)

## Reporting a problem

When something goes wrong, click the **left stick** or press **F4** (F12, the key up to 1.0.3, still works). The game saves a capture in `bug_reports\`:

- a screenshot of the screen
- a text report of what the game is doing: the level, the players, your settings, your mods, and exactly where the game's code is
- the log

It works even if the game has frozen. You can switch the button off in **Settings**.

Then open the launcher's **Play** tab and press **Report a problem**. It asks what kind of problem it was, how often it happens, what happened and what you were doing just before. **Send report** sends it to the port's maker over the internet. **Save as a zip** sends nothing: it makes the zip in the game folder's `Reports\` folder, to attach to a new issue on GitHub (the launcher offers to open the page).

- **Suggest an idea** sends an idea the same way, without any files.
- **My reports** shows what you sent and the answer: being looked at, fixed in which version, or a question you can answer there.
- Please write in English, without web addresses.
- Nothing is sent until you press a Send button.

A report holds:

- your answers, the launcher's version and your Windows version
- the game's logs of the last three runs (`buffy_log.txt` and the two before it), `buffy_out.txt` and `xbox_kernel.log`
- `buffy_settings.ini`
- the list of your ticked mods and each mod's `mod.ini` (not the mods' files)
- how many saves you have and how big each is (never a save, and not its name)
- the captures the game saved in the last day (three at most), with their screenshots unless you untick them
- a contact, such as a Discord name, if you give one (only the port's maker sees it)

IP addresses and your Windows user name are taken out of every text file in it.

---

## Your saves

**Saves** are plain files, one per save, in the game folder's `SaveData\` folder (`BUFFY A.sav`, `BUFFY B.sav`, `BUFFY C.sav`). Copy them to back them up or to move them to another PC. The launcher's **Saves** tab backs them up and restores them. Saves from versions before 0.4 used the Xbox layout (`UDATA\`). They're converted the first time you start the game or open the Saves tab, and the originals are kept in `SaveBackups\`. Nothing else is written: versions before 0.5 also kept an `XboxData\` folder of Xbox system files, which is no longer used and can be deleted.

---

## Troubleshooting

- **The launcher says the disc image isn't Chaos Bleeds.** Only the **Xbox** version is supported, and the image must be a full disc image, not just the game partition.
- **The launcher (or the game) says the disc is a different release.** The port runs the European (PAL) release, version 2, and the North American release, version 1, each with its own executable (`buffy_chaos_bleeds.exe` and `buffy_chaos_bleeds_usa.exe`, which the first starts for a North American install). Another release would start and then stop before the title screen, so the game checks and says so instead.
- **There are no cutscene movies.** FFmpeg wasn't available during install. Get FFmpeg, then install again with **Convert the game's movies** ticked.
- **The game closed unexpectedly.** `buffy_log.txt` beside the exe records why. Please include it when you report a problem.
- **The game shows a black window, or closes at start.** In the launcher's **Settings**, set **Renderer** to **Direct3D 11**, and update your graphics driver. Please report it with `buffy_log.txt`: its `[VK]` lines say what Vulkan found.
- **Something is drawn wrong** (missing or odd-looking graphics). In the launcher's **Settings**, switch **Renderer** between **Vulkan** and **Direct3D 11** and see whether it looks right in either. Either way, click the left stick or press F4 while it shows, then send a report from the launcher (**Play**, **Report a problem**).
- **Player 2's window is missing.** On player 1's pause menu, go to **Co-op**, then **Screens**, and choose **Two Windows** again. The window opens on the primary screen, and you can drag it from there.

---

## Updates

From v0.3.0 the launcher updates itself. When it starts, it checks [Releases](https://github.com/KaikoClanworth1/buffy-chaos-bleeds-pc/releases) and offers any newer version. You can also press **Check now** in the **Updates** box on the **Play** tab. An update replaces the programs, shaders and the mods that come with the release. Your saves, settings and your own mods are kept. The download is checked against the SHA-256 that GitHub lists before anything is replaced. To stop the check at startup, untick **Check when the launcher starts**.

**Coming from v0.1.0 or v0.2.0:** those versions have no updater. Download the latest zip once and unzip it over your launcher's folder.

---

## Achievements in RecompLauncher

Started from [RecompLauncher](https://recomplauncher.com/game/buffy-chaos-bleeds-pc), the game tells it what you've done: each story level you finish, the secrets you find and your Slayer ratings. RecompLauncher shows the achievements and keeps them.

- **Outside RecompLauncher** nothing is sent anywhere, and the game plays the same.
- **Earned while you play** counts in full. What a loaded save already had is kept, but not ranked.
- **With a mod ticked**, achievements are kept as casual, since mods can change the game.
