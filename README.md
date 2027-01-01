# Saturn League

Original car football game for the Sega Saturn: drive, jump, boost, ride the walls and put the ball in the goal. 1 vs 1, split screen, 2 vs 2 with a CPU partner, and practice.

Made with [Claude Code](https://claude.com/claude-code) on top of [LibSaturn](https://github.com/celsowm/libsaturn).

Tested in emulators only (Mednafen, Ymir). It has not run on a real Saturn yet.

| | |
|---|---|
| ![Main menu](docs/screenshots/menu.png) | ![Match](docs/screenshots/match.png) |
| ![Split screen](docs/screenshots/split-screen.png) | ![2 vs 2](docs/screenshots/2v2.png) |

## Building

Needs an SH-2 GCC toolchain, an installed LibSaturn, and the LibSaturn sources in `../lib-saturn` (disc tools). See `PLANO.md` (Portuguese) for the design.

```sh
cmake --build build/game --target league_disc
```

Sound and music credits are in `assets/audio/CREDITS.md`; the font licences are in `assets/fonts`. Original game, not affiliated with Sega, Psyonix or Epic Games.
