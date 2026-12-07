# igi-linux-engine
Native C++17 &amp; OpenGL game engine prototype for Project I.G.I. on Linux (SDL2, OpenGL, custom .RES/.HMP/.TEX/ILSF asset loaders).
# IGI-Linux C++17 / OpenGL Engine Prototype

A native Linux C++17, SDL2, and OpenGL prototype engine built to load and render original **Project I.G.I.** game assets directly on Linux without Windows emulators or translation layers.

## Implemented Features

* **3D Mesh & Level Loader:** Parses `.RES` containers (`NAME`/`BODY`) and embedded `MEF` (`XTVC`/`ECFC`) vertex and triangle data, ordered using `LEVEL*.DAT` rankings.
* **Terrain Heightmap Sampling:** Loads `TERRAIN.HMP` heightmap patches with terrain elevation collision and ground clamping.
* **Texture & Audio Support:** Decodes `LOOP` v2 `.TEX` textures into OpenGL RGBA textures and streams `ILSF`-headered `.WAV` ambience and hit effects via SDL2 Audio.
* **Gameplay & Physics Prototype:** Includes first-person movement (`WASD`, sprint, crouch, jump), relative mouse look, raycast weapon firing with AABB pre-pass, enemy guard patrols, extraction zone trigger, and OpenGL HUD bars.

## Controls

* **Move / Sprint / Crouch / Jump:** `W A S D`, `Left Shift`, `C`, `Space`
* **Look / Mouse Look:** `Arrow Keys` or `M` to toggle mouse look
* **Fire / Reload & Reset:** `Left Click` or `F` to fire; `R` to reset wave; `H` to reset spawn position
* **Switch Level:** `1`–`9` (requires corresponding `LEVEL1`–`LEVEL9` data folders)
* **Quit:** `Esc` or close window

## Build & Run

### Dependencies (Linux Mint / Ubuntu)
```bash
sudo apt update && sudo apt install -y g++ libsdl2-dev libgl1-mesa-dev libglu1-mesa-dev
