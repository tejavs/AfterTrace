# AFTERTRACE: notes for Claude

Engine-free C++ LAN party FPS for Windows, built to the GDD v1.1 developer spec. Every player is invisible.
You only see **echoes**: hologram afterimages of where other players were about 2 s ago (moving, jumping,
shooting, getting hit). Read `README.md` for the technical design and `docs/ROADMAP.md` for milestones.

## Current state (2026-12-30)
- **Version:** 1.0.0, public name "Aftertrace: Echoes of the Unseen", live at
  https://sai-teja.itch.io/aftertrace-echoes-of-the-unseen (page text in `docs/itch/`). A browser version for CrazyGames is in
  progress: phases 1 and 2 are done except the covers and videos. The next Windows release should include the
  results-screen fix and lighter maps made since 1.0.0. Plan: https://claude.ai/artifact/CcB8k9Rp7zk6uHeCx8cjJ1. Milestones M0–M9 done (M9: sound in `src/audio/`, background map loading, test report,
  handoff ZIP; M8: optional rounds, live standing + scoreboard, Settings menu
  with mouse/view/display/audio/key bindings in `src/game/Settings.*`), plus extras m7.1 (guide, countdown/timer/sudden death/
  results/rematch), m7.2 (Station Core and Neon Rooftops maps), m7.3 (Snare Grenade pick-ups),
  m7.4 (own echoes hidden; stronger hit feedback with damage numbers, HEADSHOT, ELIMINATED),
  m7.5 (an eliminated player's real body stays `combat.corpse_seconds` = 3 s, then dissolves),
  m7.6 (bots: Practice vs bots from the main menu, or bots in a LAN lobby; `src/net/Bot.*`, `bot.*` tuning).
- **Build:** `dist\AFTERTRACE-1.0.0-win64.zip` is the only build kept (the user does not want the handoff ZIP there).
- **Tests:** `ctest --test-dir build -C Release`: sim 102/102, net 159/159, asset 47/47.
- **Next:** no milestone is planned after M9. Act on playtest feedback; the two-PC checklist is in
  `docs/TEST_REPORT.md`. Assists stay in code, 0 points and hidden, for a later team mode.
- **Never tested:** real play on two separate PCs; how the sounds sound (chosen by measurement, not by ear); how the grenade slow (45%, 8 s) and the rooftop bridge
  width feel; a revealed player up close; the new hit effects and fallen bodies with real kills
  (only with `--test-hits`, which also drops a body 4 m ahead at the fake kill).
  Bots were only tested headless (net tests) and in one short practice match: their difficulty levels
  have not been played by a person yet. M8 settings (fullscreen switch, rebinding, UI scale) were only checked in
  screenshots, not clicked through by a person.

## Rules the user set
- No game engine. Stack: C++20, CMake + VS2022 (v143), Win32 + raw input, Direct3D 11, ENet, Dear ImGui,
  static CRT, own glTF/OBJ loaders. Keyboard and mouse only. Windows keeps LAN play;
  the browser version is added beside it (bots first, online play only after CrazyGames' trial; web players unlock
  characters and echo colours by playing). List every third-party
  library and art pack, with its licence, in `docs/DEPENDENCIES.md`.
- The user starts milestones explicitly ("Start M<n>"). Don't begin one unasked.
- Keep only the latest build in `dist`: delete older ZIPs and folders after packaging.
- Raise the project `VERSION` in `CMakeLists.txt` whenever the network format changes
  (`src/net/Protocol.*` or anything serialised). Builds refuse a version mismatch.
- Art only from CC0 sites: quaternius.com, ambientcg.com, polyhaven.com, kenney.nl. Downloading needs
  the user's explicit OK. Prefer packs the user downloaded themselves. Raw packs go in `art_src/`
  (`characters`, `weapons`, `maps`, `audio`; not shipped), used files in `assets/`.
- git: the user wants work committed straight to `main`, including `build/` and `dist/`. Ask before every commit and
  again before every push.
- Other players never make live sounds, and echoes sound only when in view: sound must not leak positions.
- Stop only processes you started, by PID.
- Update `README.md`, `docs/ROADMAP.md`, `docs/README_PLAYERS.txt`, the in-game guide
  (`src/game/HowToPlay.cpp`) and `docs/DEPENDENCIES.md` with each feature.
- Never name the game "Screencheat": that's an existing game (the folder used to be called that).

## Build, test, package
- Full build and ZIP: `powershell -File tools/build.ps1 -Config Release -Package`. Run it from the
  **PowerShell tool**: from Bash it silently does nothing.
- Developer handoff ZIP, only when asked, after packaging: `powershell -File tools/handoff.ps1`.
- Quick compile from Bash: `cmake --build build --config Release`. After adding source files, run
  `cmake -S . -B build` first (sources are globbed).
- Tests: `ctest --test-dir build -C Release` (`-V` for each check).
- Net test sections need increasing host input sequence numbers: Abilities 2000000, grenades 2500000,
  match flow 3000000. The Bots section uses its own hosts (ports +10) and runs last.

## Browser version
- Build `python -I tools/build_web.py` (about 40 s; needs the WebGL module of Unity 6000.3.10f1 or `EMSDK_ROOT`). Preview:
  `.claude/launch.json` "web", port 8090. Speed: `node tools/perf_web.mjs`. Options such as `?auto&bots=7`: see README.
- A change to `Renderer.cpp` / `Shaders.h` needs the same change in `src/web/RendererWeb.cpp` / `ShadersWeb.h`.
- In shared code: open files with `filePath()`, no Windows calls (put them behind `src/platform`), no threads.
- Web-only behaviour hangs on `kWebVersion` (`src/core/Build.h`). Training, levels and download packs: see README.
- The preview pane refuses mouse capture and runs at 30 fps; test the mouse in a real browser.

## Running and screenshots
Launch from `build/Release` (`AFTERTRACE.exe`), always with `--portable` (else it uses the user's own settings in
`%LOCALAPPDATA%\AFTERTRACE`) and `--mute`. Logs then go to `build/Release/aftertrace_<name>.log`.
- Store shots: `--promo` (no hints or status line), `--record <folder> <n>`, `--credits`.
- Host: `--name Hosty --host --autostart N --map <file>.map --screenshot <png> --shot-at-match <s>`.
- Client: `--name X --join 127.0.0.1 --ready`.
- Practice: `--practice --bots N --bot-skill 0|1|2 --autostart N+1` (also `--host --bots N`).
- Rounds: `--rounds 3 --match-seconds 12`. Settings screen: `--settings <tab 0-3> --frames 60`.
  Lobby map preview: `--practice --map <file>.map [--map-view] --frames 90`.
- Give the host the later shot time: it ends the session when it exits. With 2 players the spawn order
  is fixed; with 3 it varies.
- Test switches: `--walk`, `--fire`, `--look-yaw/--look-pitch <deg>`, `--scan-at/--clone-at/--grenade-at <s>`,
  `--test-grenades <n>`, `--test-hits <s>` (fake hit confirmations for the HUD, plus a fake body), `--weapons A B`,
  `--match-seconds`, `--how-to-play <page>`, `--debug-players`, `--outfit`, `--preview-anim`.
- Maps (`assets/maps`): `test_arena`, `ruins_courtyard`, `station_core`, `neon_rooftops`. The test arena has
  a wall between the first two spawns, so automated hits don't happen there.

## Maps
Generated by Python scripts sharing `tools/maps/kitlib.py`. It copies the used OBJ pieces, rewrites
`map_Kd` to local names, scales, pads flat collision to 20 cm and writes `kit.txt`, the `.map`,
`License.txt` and `pickup` lines. `kitlib.build` wipes the kit folder first.
- `python -I tools/maps/make_station.py art_src/maps/ModularSciFiMegaKit .`
- `python -I tools/maps/make_rooftops.py art_src/maps/CyberpunkGameKit .` (scaled 1.25; kill plane at y = −30)
- `python -I tools/maps/make_ruins.py "art_src/maps/UltimateModularRuins/Ultimate Modular Ruins Pack - Aug 2021/OBJ" .`

## Sounds
Generated into `assets/audio` (the folder is wiped first) from the Kenney packs; volumes can be tuned in `sounds.cfg`:
`node tools/audio/ogg2wav.mjs <tmp> art_src/audio/*/Audio`, then `python tools/audio/make_sounds.py <tmp> .`
Use `--mute` when running several copies. The log lists every sound played on exit.

## Where things live
- `src/sim/`: shared deterministic simulation (movement, echoes, weapons, grenades). `assets/config/tuning.cfg`
  holds every gameplay value (`echo.*`, `grenade.*`, weapons…).
- `src/net/HostServer.cpp`: authoritative match logic (hits, damage, abilities, grenades, pick-ups,
  snapshots). `src/net/Protocol.*`: message formats. `src/net/GameClient.*`: client side.
- `src/game/App.cpp`: client loop, input, rendering glue. `EchoView.cpp`: echo drawing (own echoes are
  skipped when `echo.own_echo_opacity` is 0). `CombatHud.cpp`: HUD, hit markers, damage numbers.
  `HowToPlay.cpp`: in-game guide.
- `src/render/`, `src/asset/`, `src/platform/`: D3D11 renderer, glTF/OBJ loaders, Win32.
- `tests/sim_tests.cpp`, `tests/net_tests.cpp`, `tests/asset_tests.cpp`.

## Gotchas already solved
- ImGui `draw` functions are const: HUD state touched there must be `mutable`.
- Qualify `XMFLOAT4X4` as `DirectX::` in `App.cpp`.
- Some files use CRLF line endings (e.g. `src/net/GameClient.cpp`). Scripted find-and-replace must
  handle that.
- The Lit pixel shader discards texture alpha < 0.5 (decals and signs need it).
- Zero-thickness kit wall pieces have no collision: kitlib pads them to 20 cm.
