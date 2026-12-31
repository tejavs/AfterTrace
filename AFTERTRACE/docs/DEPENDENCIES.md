# AFTERTRACE dependencies

No game engine is used (GDD v1.1 §3). Everything below is a library or an operating-system component.
Third-party source is vendored unmodified in `third_party/` and compiled into the exe (static linking).

## Third-party libraries

| Library | Version | Source | License | Used for |
|---|---|---|---|---|
| ENet | 1.3.18 (tag `v1.3.18`, commit `2662c0de`) | https://github.com/lsalzman/enet | MIT (`third_party/enet/LICENSE`) | UDP networking: reliable + unreliable messages, connections, timeouts |
| Dear ImGui | 1.93.1 (tag `v1.93.1`, commit `1ddd7ee1`) | https://github.com/ocornut/imgui | MIT (`third_party/imgui/LICENSE.txt`) | Menus, lobby, HUD, notices; Win32 + DirectX 11 backends |
| DirectXMath (browser build only) | Windows SDK 10.0.26100 | https://github.com/microsoft/DirectXMath | MIT (`third_party/directxmath/README.txt`) | Vector and matrix math |

The browser build is compiled with Emscripten (MIT / University of Illinois licence), not shipped itself, and uses Dear
ImGui's built-in vector font (MIT).

Only the files needed to build are vendored (ENet `unix.c` and Dear ImGui demo/examples are omitted).

## Operating-system components (part of Windows 10/11, not shipped)

| Component | Used for |
|---|---|
| Win32 API (user32, kernel32, shell32) | Window, raw mouse input, timing, command line |
| Direct3D 11 / DXGI, D3DCompiler (d3dcompiler_47.dll) | Rendering, runtime shader compilation |
| Winsock 2 (ws2_32), IP Helper (iphlpapi) | Networking, LAN discovery broadcast, listing local IP addresses |
| WIC (windowscodecs), COM (ole32) | Saving screenshots as PNG, decoding model textures (PNG/JPEG) |
| winmm, dwmapi | Timer resolution; used by the Dear ImGui Win32 backend |
| XAudio2 2.9 (xaudio2_9.dll) | Sound effects |
| DirectXMath (Windows SDK 10.0.26100, MIT) | Vector/matrix math, header only |
| MSVC C/C++ runtime (VS 2022 toolset) | Statically linked (/MT): no Visual C++ redistributable needed |

Models are read by the game's own glTF 2.0 loader (`src/asset/Model.cpp`) and JSON reader (`src/core/Json.cpp`):
no model library is used. Sounds are WAV, read by `src/asset/Wav.cpp`.

## Art and audio sources

All art comes from CC0 (public domain) sources: Quaternius, ambientCG, Poly Haven, Kenney. Raw downloads are kept in
`art_src/` (`characters`, `weapons`, `maps`, `audio`; not shipped); the files the game uses are copied into `assets/`.

| Pack | Author | Source | License | Used | Status |
|---|---|---|---|---|---|
| Universal Animation Library — Standard (Jun 2026, v3.0) | Quaternius | https://quaternius.itch.io/universal-animation-library | CC0 1.0 (`assets/models/characters/UAL_License.txt`) | `UAL1_Standard.glb`: mannequin (fallback character) + 43 animations; sprint, jump, crouch, reload and dance are retargeted onto the outfits | In use (M4) |
| Ultimate Modular Characters (Ultimate Modular Men, Feb 2022) | Quaternius | https://quaternius.com/packs/ultimatemodularcharacters.html | CC0 1.0 (`assets/models/characters/outfits/License.txt`) | 11 outfits (`outfits/*.gltf`, Individual Characters glTF) with their own run/idle/gun/hit/death clips | In use (M5) |
| Ultimate Modular Ruins Pack (Aug 2021) | Quaternius | https://quaternius.com/packs/ultimatemodularruins.html | CC0 1.0 (`assets/models/ruins/License.txt`) | 31 OBJ pieces of the Ruins Courtyard map (`assets/models/ruins/`) | In use (M5) |
| Modular SciFi MegaKit — Standard (free) | Quaternius | https://quaternius.com | CC0 1.0 (`assets/models/station/License.txt`) | 30 OBJ pieces and 7 textures of the Station Core map (`assets/models/station/`) | In use (0.1.0-m7.2) |
| Cyberpunk Game Kit | Quaternius | https://quaternius.com | CC0 1.0 (`assets/models/rooftops/License.txt`) | 17 OBJ pieces (scaled 1.25) and the sign texture of the Neon Rooftops map (`assets/models/rooftops/`); `Pickup_Tank` as the Snare Grenade (`assets/models/pickups/`) | In use (0.1.0-m7.2) |
| Modular Sci-Fi Guns (Nov 2021) | Quaternius | https://quaternius.com/packs/scifimodularguns.html | CC0 1.0 (`assets/models/guns/License.txt`) | 3 guns in `assets/models/guns/`: Pistol_1 = Pulse Pistol, Grenade_2 = Scatter Blaster, Sniper_2 = Rail Shooter (first person, in echo holograms' hands, lobby preview) | In use (M6) |
| Sci-Fi Sounds 1.0, Impact Sounds 1.0, Interface Sounds 1.0, Digital Audio | Kenney | https://kenney.nl/assets | CC0 1.0 (`assets/audio/License.txt`) | 52 WAV files in `assets/audio/`, trimmed, layered and levelled by `tools/audio/make_sounds.py` | In use (M9) |
| Kenney Fonts | Kenney | https://kenney.nl/assets/kenney-fonts | CC0 1.0 (`web/fonts/License.txt`) | `Kenney Future` for the logo, headings and clock of the browser version (`web/fonts/`) | In use (web) |
