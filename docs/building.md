# Building from source

[← Back to the main page](../README.md)

<p align="center">
  <img src="images/build-pipeline.svg" alt="XBE to xboxrecomp to C to CMake to exe" width="100%">
</p>

The translated game code is **generated on your machine from your own disc**. It isn't stored here.

**You need:**

- **Visual Studio 2019 Build Tools**: MSVC 14.29, x64.
- **CMake 3.20** or newer.
- **Git Bash**.
- **Python 3.12** with `capstone`: run `pip install capstone`.

**Steps:**

0. Clone with the submodules (the Vulkan renderer's libraries: glslang, Vulkan-Headers, volk and VMA; no Vulkan SDK needed):
   ```bash
   git clone --recursive https://github.com/KaikoClanworth1/buffy-chaos-bleeds-pc.git
   ```
   In a clone you already have, run `git submodule update --init` instead.
1. Unpack your disc into `game_files/` at the root of this repository. You need `DEFAULT.XBE`, `Buffy.map` and the `Buffy/` data folder. Either:
   - run xboxrecomp's unpacker:
     ```bash
     cd xboxrecomp && python -m tools.xiso unpack "path/to/your.iso" -o ../game_files
     ```
   - or install with a built launcher and copy the files across.
2. Generate the C code:
   ```bash
   bash port/tools/regen.sh
   ```
   The European disc is the one the build starts from: its `Buffy.map` names the game's functions. For the North American executable as well, unpack that disc into `game_files_usa/` and run:
   ```bash
   bash port/tools/regen_usa.sh
   ```
   It pairs that release's functions and addresses with the European release's (`port/tools/xbe_match.py`) and recompiles it into `port/src/recomp/gen_usa/`; the build then makes `buffy_chaos_bleeds_usa.exe` from the same source, with the addresses translated (`port/tools/translate_release.py`).
3. Build:
   ```bash
   cmake -S port -B port/build -A x64
   ```
   ```bash
   cmake --build port/build --config Release
   ```
4. Put a playable copy in `GAME/`, next to the build:
   ```bash
   bash port/tools/deploy.sh
   ```
   Or make a shareable folder that has no game data in it:
   ```bash
   bash port/tools/package.sh
   ```

**Repository layout:**

| Path | What's there |
|---|---|
| `port/src/` | The PC side: graphics, audio, input, movies, menus, settings, mods and co-op. |
| `port/launcher/` | The Win32 launcher, with all its tabs. |
| `port/mods/` | The bundled mods. |
| `port/tools/` | Regeneration, deploy and packaging scripts. |
| `xboxrecomp/` | The static recompiler and Xbox runtime. It's vendored with changes for this port. |
| `xboxrecomp/src/gpu/` | The GPU layer: one small API (`gpu.h`) with a Vulkan backend and a Direct3D 11 backend. The native renderer draws through it. |
| `xboxrecomp/third_party/` | Git submodules for Vulkan: glslang (turns the HLSL shaders into SPIR-V), Vulkan-Headers, volk (loads Vulkan at run time) and the Vulkan Memory Allocator. |
