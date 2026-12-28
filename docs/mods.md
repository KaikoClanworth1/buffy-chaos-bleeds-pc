# Mods, texture packs and story co-op

[← Back to the main page](../README.md)

- [What each mod does](#what-each-mod-does)
- [Texture packs](#texture-packs)
- [Story co-op guide](mods.md#story-co-op-guide)

---

## What each mod does

<p align="center">
  <img src="images/mods-overlay.svg" alt="A mod folder is ticked in the launcher and laid over the game files" width="100%">
</p>

Mods live in the game folder's `mods\` folder. Tick them in the launcher's **Mods** tab and click **Apply mods**. A mod is laid *over* the game files and never written into them, so unticking it removes it completely. **None of these mods change your saves.**

<p align="center"><img src="screenshots/launcher-mods.png" alt="Launcher Mods tab" width="60%"></p>

| Mod | What it does | Works in |
|---|---|---|
| 🧛 **Story co-op** *(experimental)* | A second player joins the story. Press **Start on controller 2** during a level and pick one of the **six story characters**. Both players share one inventory, and each gets their own camera, pause menu and window. See the [co-op guide](mods.md#story-co-op-guide). | Story |
| 🔄 **Player 1 Change Character** | Adds **Change Character** to player 1's pause menu. You can carry on the story as any of the six story characters. | Story |
| 💜 **Tara** *(character mod)* | Adds **Tara** to the in-level Character Select, after the story characters. She plays as Willow (same moves, spells and inventory) with her own look and Willow's voice. Her story boss model and vampire Tara are two more outfits. A character mod is a `[Character]` section in `mod.ini`: `BaseCharacter` (whose moves) and `LookRow` (whose look). | Story |
| 🕴️ **Evil Giles** *(character mod)* | Adds **Evil Giles** (Ripper, the boss) to the in-level Character Select. His boss model is put on Willow's rig (the bones converted, so every player animation drives him): her spells, stake and pickups. `Model` in `[Character]` names any model file to wear; `BaseCharacter` whose moves. Its other outfit is the Ripper, his demon form. | Story |
| 👗 **Outfits** | On the in-level Character Select, **X** changes the highlighted character's outfit (each player picks their own); a message says which. A character mod lists its outfits with `Outfits = model:skin, model:first-last` in `[Character]`. | Story |
| 🎬 **Story character outfits** | More outfits for the story characters from their cutscene and special models: Buffy 3, Willow 4, Xander 3, Faith 3, Spike 2 (`[Outfits]` in `mod.ini`). | Story |
| 🎭 **Story cast (character mods)** | One mod each, on the in-level Character Select: **Ethan Rayne**, **Anya**, **Anyanka**, **Adam**, **Civilian (Man)** and **(Woman)**, **Soldier**, **Cyborg**, **Skeleton**, **Vampire** (21 outfits), **Vampire (Woman)** (10) and **Vampire (Leader)** (7). Each is the story's own model on a story character's moves. | Story |
| 🧙 **Always play as Willow** | You play every story level as Willow, whoever the level normally uses. A level built around another character's abilities may be harder as Willow, or impossible to finish. | Story |
| ✨ **Willow: every spell from the start** | Willow has all **14 spells** from her first level instead of learning them as the story goes on. | Story and multiplayer |
| 👥 **Unlock all multiplayer characters** | Every character on the multiplayer Character Select can be picked without unlocking them in the story first. | Multiplayer |
| 🗺️ **Unlock all multiplayer arenas** | Every arena on the multiplayer Arena Select is open. | Multiplayer |

<details>
<summary><b>Making your own mod</b></summary>

```
mods\
  my-mod\
    mod.ini          name, description, optional [Patches] switches
    files\           replacement game files, laid out like the game folder
      Buffy\...
```

Here's an example `mod.ini`:

```ini
[Mod]
Name = My mod
Author = You
Version = 1.0
Description = What it does, in one or two sentences.

[Patches]
; optional switches built into the port:
; UnlockAllMultiplayerCharacters, UnlockAllMultiplayerArenas,
; UnlockAllWillowSpells, AlwaysPlayAsWillow,
; StoryCoop, StoryCoopScreens (1/2/3), Player1ChangeCharacter
```

The launcher's order decides which mod wins if two mods replace the same file. Use **Move up** and **Move down** to change the order. `mods\README.txt` in the installed game has the full details.

</details>

---

## Texture packs

Like Dolphin and PCSX2, the port can **dump** the game's textures and **load** replacements for them. You can use HD remakes, fixes, recolours or whole texture packs. Switch it on in the launcher's **Textures** tab.

<p align="center"><img src="screenshots/launcher-textures.png" alt="Launcher Textures tab" width="60%"></p>

Everything lives in the game folder:

```
textures_replacement\
  dump\    the game's textures, saved as you play (when Dump is on)
  load\    your replacements (when Load is on); subfolders are fine
```

**Making a pack:**

1. Tick **Dump textures while playing** and play through the parts you want to change. Each texture is saved once, as a PNG, for example `buffy_256x256_049c2d6e895bf871_06.png`.
2. Copy the ones you want into `load\` and edit them.
   - **Any size works.** 2× or 4× the original looks sharper, and the port builds the mipmaps for you.
   - **Keep the 16-character code in the file name.** The rest of the name can change, so `…049c2d6e895bf871_06_HD.png` still matches.
   - Keep the transparent parts transparent.
   - **PNG or DDS.** A DDS can be compressed (DXT1, DXT3 or DXT5) or uncompressed 32-bit.
3. Untick **Dump**, tick **Load custom textures**, and play.

**Sharing a pack:** zip your folder from `load\`. Other players unzip it into their own `load\` folder. Tick **Load them all when the game starts** to avoid a small stutter the first time each texture appears; it uses more memory.

> The texture code comes from the texture's contents, not where it sits in memory, so a pack works on every PC, phone and run.

---

## Story co-op guide

<p align="center">
  <img src="images/coop-screens.svg" alt="Two windows, split screen, or one screen" width="100%">
</p>

<p align="center">
  <img src="screenshots/coop-two-windows.jpg" alt="Two windows: player 1 on the left, player 2 on the right" width="100%"><br>
  <sub><b>Two Windows</b>: player 1's window (left) and player 2's (right), each with its own camera</sub>
</p>

<table>
  <tr>
    <td width="50%"><img src="screenshots/coop-join.jpg" alt="Player 2 picks a character"><br><sub>Player 2 presses <b>Start</b> and picks a character</sub></td>
    <td width="50%"><img src="screenshots/pause-coop.jpg" alt="Pause menu with Co-op and Change Character"><br><sub>Player 1's pause menu, with <b>Co-op</b> and <b>Change Character</b></sub></td>
  </tr>
</table>

| To… | Do this |
|---|---|
| **Join** | During a story level, press **Start** on controller 2. Pick a character with **A**, or back out with **B**. You appear next to player 1. |
| **Change character or drop out** (player 2) | Press **Start** on controller 2. Your menu has **Continue**, **Change Character** and **Drop Out**. |
| **Catch up** (player 2) | Press **Back** on controller 2 to teleport to player 1. |
| **Get back up** | If player 2 falls, they respawn beside player 1 a few seconds later. |
| **Co-op options** (player 1) | Pause, then choose **Co-op**. |

On player 1's **Co-op** page:

- **Screens**: *Two Windows*, *Split Screen* or *One Screen*. You can switch at any time. With two windows, drag player 2's window to another monitor or TV.
- **Friendly Fire**: whether the players can hurt each other.
- **Shared Inventory**: keys and items picked up by either player go into both inventories. Each player still selects their own item. A character's own weapon and Willow's spells stay their own. Picked-up weapons such as the shovel are shared too, so one that breaks or is knocked out of a player's hands is gone for both. Switch this off to give each player their own items.
- **Back Brings Player 2**: whether player 2's **Back** button teleports them.
- **Player 2 Respawn**: how long before player 2 gets back up.
- **Drop Out Player 2**: removes player 2 from the game.

```mermaid
sequenceDiagram
    participant P1 as Player 1 (pad 1 + keyboard)
    participant G as Game
    participant P2 as Player 2 (pad 2)
    P2->>G: Start (in a story level)
    G-->>P2: Character Select (story characters)
    P2->>G: A
    G-->>P2: spawns beside Player 1, own camera / window
    P1->>G: Pause → Co-op → Screens
    G-->>P1: Two Windows / Split Screen / One Screen
    P2->>G: Back
    G-->>P2: teleported to Player 1
```

> Co-op is **early work**. The first mission has been played through; later levels haven't been tested yet. Cutscenes and menus show on both screens.
