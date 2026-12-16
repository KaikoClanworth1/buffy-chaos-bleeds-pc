Buffy the Vampire Slayer: Chaos Bleeds - PC port (work in progress)

Start with "Buffy Launcher.exe":

  Install   Choose your Xbox disc image of the game (ISO or XISO) and a folder;
            the launcher copies the game out of it and sets up the PC version
            there (about 4 GB). The disc image is only read. The movies are
            converted for PC playback with FFmpeg; if it is not on the PC, the
            launcher offers to download it (or the game simply skips movies).
  Play      Starts the game. Its Updates box checks GitHub for a newer
            release when the launcher starts (untick to stop that) and
            updates in place: the programs, shaders and the mods that come
            with the release are replaced; saved games, settings and your
            own mods are kept.
  Settings  Fullscreen or windowed, resolution (1080p and other widescreen
            sizes, or the original 4:3), VSync, skipping the intro movies,
            how widescreen is framed (by default the original side-to-side
            view with the top and bottom trimmed, which avoids pop-in and
            clipping at the edges; untick for the wider view), and
            inverting the camera left / right.
  Mods      Mods go in the game folder's mods\ folder (mods\README.txt
            explains the layout); tick them here. They replace game files
            without changing them, so unticking a mod removes it.
            "Story co-op" adds a second player to the story: press Start on
            controller 2 during a level, pick a character, and player 2's
            window opens - drag it to another monitor or TV, or go
            fullscreen (Alt+Enter) to fill both screens. Player 1's pause
            menu has a Co-op page (split screen, friendly fire, ...);
            player 2's Start gives Change Character and Drop Out, and
            their Back button brings them to player 1.
  Textures  Texture packs, as in Dolphin and PCSX2, in the game folder's
            textures_replacement\ folder. "Dump textures" saves each
            texture the game shows, once, as a PNG in dump\; "Load custom
            textures" replaces a texture with the image in load\ that has
            the same 16-character code in its name (any size; subfolders
            are fine). textures_replacement\README.txt explains more.

The game itself is buffy_chaos_bleeds.exe; keep the installed folder together
(the exe reads default.xbe and the Buffy\ data folder beside it). Each save is
one file in SaveData\ (BUFFY A.sav and so on): copy them to back them up or to
move them to another PC. Saves from versions before 0.4 (the Xbox layout in
UDATA\) are converted the first time the game or the launcher's Saves tab
runs; the originals are kept in SaveBackups\. Nothing else is written (an
XboxData\ folder from before 0.5 is no longer used and can be deleted).

Controls (keyboard, while the game window is focused):
  Enter = Start      Space = A        Backspace = B      E = X     Q = Y
  Esc   = Back       Arrows = D-pad   WASD = left stick  IJKL = right stick
  Z / C = Black / White               Left Shift / F = left / right trigger
Up to four Xbox-style (XInput) controllers work, in any USB/wireless slots:
the first is player 1 (together with the keyboard), the next player 2, and
so on, for multiplayer. Rumble goes to each player's own pad (set BUFFY_NO_RUMBLE=1 to turn rumble off). LB/RB are the Xbox's
Black/White buttons.

Renderer: the native renderer draws the game's own Direct3D calls, through
Vulkan (the default; Direct3D 11 where Vulkan 1.3 is missing) or Direct3D 11
(Renderer=d3d11). No Xbox GPU is emulated: the emulated renderer is gone
in 0.5, and a Renderer=emulated setting starts Vulkan.

Current state: boots to the title screen and main menu with graphics (Direct3D
11) and sound (Windows DirectSound). Movies play with sound from the
Movies folder; press Start to skip one (BUFFY_SKIP_MOVIES=1 skips all). Xbox pixel shaders (register combiners),
all four texture stages, fog and W-buffer depth are emulated; the title
screen and menus render like the original, including the glowing menu
selector, at a steady 60 fps (set BUFFY_UNCAPPED=1 to remove the cap).
New Game works: the first level (Magic Box) loads and is playable, with
cutscenes, combat and saving, at a steady 60 fps.
PC options (in the game's own menus):
  Options page:  PC Settings - opens a page with the PC options below, plus
                               Fullscreen, FPS Limit (30 to 360), Show FPS
                               (a counter) and Debug Overlay (frame rate,
                               frame times, renderer, resolution, GPU).
                 Resolution  - Left/Right picks the size the game is drawn
                               at: 1920x1080 (default), 2560x1440, 3840x2160
                               or 1280x720 are widescreen (16:9); 640x480,
                               1280x960, 1920x1440 and 2560x1920 are the
                               original 4:3. In widescreen, gameplay uses the
                               game's own 16:9 mode (wider view, HUD moved to
                               the edges); menus and movies stay 4:3 with
                               black bars at the sides, as on a widescreen TV.
                 VSync       - A or Left/Right toggles it.
  Main menu:     Exit        - quits the game.
  Alt+Enter or F11 switches between a window and borderless fullscreen.
  These are saved in buffy_settings.ini beside the exe.

Reporting a problem: click the left stick (any controller) or press F4 while
playing (F12 still works), and the game saves a folder in bug_reports\ beside
the exe: a screenshot, what the game is doing (level, players, settings, mods)
and the log. It works even if the game has frozen. Settings can turn the
button off. Then press Report a problem on the launcher's Play tab: it asks
what happened, and Send report sends it to the port's maker: your answers,
the logs of the last three runs, your settings, your mod list, how many saves
you have and their sizes (never a save or its name) and the last day's
captures. IP addresses and your Windows user name are taken out. Save as a
zip sends nothing: it makes the same zip in Reports\ for a GitHub issue.
Suggest an idea sends an idea; My reports shows the answers. Nothing is sent
until you press Send.
If the game closes unexpectedly, buffy_log.txt beside the exe records why
(the two runs before that are kept as buffy_log_previous.txt and
buffy_log_previous2.txt); if it freezes for 15
seconds, where it is stuck goes into the log too. Frame rate is shown in the window title.
Closing the window quits the game.

Steam Deck and Linux (experimental, untested so far): run the launcher
through Proton. In Steam, "Add a Non-Steam Game", choose Buffy Launcher.exe
(file type: All Files), and in its Properties > Compatibility force Proton
Experimental. Your Linux files are on drive Z: in the file dialogs. Add
buffy_chaos_bleeds.exe from the game folder the same way to start straight
into the game in Game Mode; on a Deck the first run is fullscreen at 720p.
Updates and the FFmpeg download work under Proton too. If something goes
wrong, please report it with buffy_log.txt (its first lines say what the game
ran on).
