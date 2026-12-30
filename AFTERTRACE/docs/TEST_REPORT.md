# AFTERTRACE test report: 1.0.0

Tested on one Windows 11 PC (NVIDIA graphics, 1920 x 1080). The automated tests were run on 1.0.0 (2026-12-30); the
scripted runs on 0.1.0-m9 (2026-12-20). 1.0.0 changes menus, version and save folder, not gameplay or network code.

## Automated tests: all pass
Run with `ctest --test-dir build -C Release -V`.

| Suite | Checks | Covers |
|---|---|---|
| Simulation | 91 / 91 | Movement, collision, stairs, jumps, weapons, echoes, grenades, maps |
| Network | 155 / 155 | Host, join, refusals, discovery, prediction, combat, abilities, match flow, rounds, bots |
| Assets and sound | 45 / 45 | Models, animation, every sound file, refusal of broken files, left / right and distance |

## Runs of the real game, scripted
| Run | Result |
|---|---|
| Practice with 4 Hard bots on Ruins Courtyard, 24 s, sound on | Finished. 98 sounds played; Windows measured real output on the sound device |
| Host and 2 players on one PC, Station Core, 40 s and sudden death | Finished. Host and both players in sync |
| Lobby with 8 players on Station Core and Neon Rooftops (screenshots) | Every hologram stands on a floor |
| Choosing Station Core in the lobby | 80 ms on the main thread (about 1.4 s in m8) |

## Not tested
- **Two separate PCs.** Every network test so far ran on one PC. Use the checklist below.
- **How it sounds.** Sounds were chosen by name and measurement and levelled automatically; nobody has judged them by ear.
- Bot difficulty, the grenade slow (45 %, 8 s) and the rooftop bridge width, as they feel to a person.
- Clicking through Settings by hand: rebinding keys, switching to fullscreen during a match.
- Windows 10, AMD or Intel graphics, and 8 people at once.

## Known issues
- Only the front left and right speakers are used on surround systems.
- If the host quits, the match ends for everyone. There is no host migration.
- The scoreboard has no ping column.

## Two-PC checklist
Both PCs need the same ZIP, on the same network.
1. [ ] Host a game on PC 1; allow it through Windows Firewall on private networks.
2. [ ] PC 2 sees the game under Join game without typing an address.
3. [ ] PC 2 sees the host's map change in the lobby.
4. [ ] Play 5 minutes. Movement is smooth on both PCs, with no jumping back.
5. [ ] Both can hit, eliminate, respawn, and use Pulse Scan, Phantom Clone and a grenade.
6. [ ] Echoes appear about 2 s late on both, with a muffled sound from the right direction.
7. [ ] Both show the same scores and the same winner.
8. [ ] Rematch works, then Back to lobby.
9. [ ] Unplug PC 2's network: PC 1 carries on, and PC 2 gets a clear message.

Tuning that playtests may change: `assets/config/tuning.cfg` (balance, bots), `assets/audio/sounds.cfg` (volumes).
