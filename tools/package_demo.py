#!/usr/bin/env python3
"""Build the disc without the sounds that may not be shared, and zip it.

Run from anywhere; the toolchain must be on PATH."""
import hashlib
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/game"
VERSION = "0.1"
LOCAL = ROOT / "assets/audio/local/engine_loop.wav"
README = f"""SATURN LEAGUE - demo {VERSION} - SEGA SATURN HOMEBREW

Car football: drive, jump, boost and put the ball in the goal.

HOW TO PLAY
Open league.cue in a Saturn emulator (Mednafen, Ymir...) with a Saturn BIOS, or use a
disc loader. Keep league.bin next to league.cue. No BIOS or emulator is included.

MODES: 1 vs 1, 2 players (split screen), 2 vs 2 with a CPU partner, practice.

SATURN PAD: D-pad steers and tilts in the air, R trigger accelerate, L trigger brake
and reverse, A drift, B jump (twice for a double jump), C boost, X ball camera,
Y look behind / roll left, Z roll right, START pause.

TESTED IN EMULATORS ONLY. It has not run on a real Saturn yet.

Made with Claude Code (Anthropic) on top of LibSaturn.
https://github.com/celsowm/saturn-league
https://github.com/celsowm/libsaturn

Original game, not affiliated with Sega, Psyonix or Epic Games.
"""


def build():
    for bank in BUILD.rglob("*"):
        if bank.name == "sound_bank.h":
            bank.unlink()
    subprocess.run(["cmake", "-S", str(ROOT), "-B", str(BUILD)], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["cmake", "--build", str(BUILD), "--target", "league_disc"], check=True, stdout=subprocess.DEVNULL)


def main():
    out = ROOT / f"build/release/saturn-league-demo-v{VERSION}.zip"
    out.parent.mkdir(parents=True, exist_ok=True)
    aside = LOCAL.with_suffix(".aside")
    if LOCAL.exists():
        LOCAL.rename(aside)
    try:
        build()
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("README.txt", README)
            archive.write(ROOT / "assets/audio/CREDITS.md", "CREDITS.md")
            for licence in sorted((ROOT / "assets/fonts").glob("*.txt")):
                archive.write(licence, f"licenses/{licence.name}")
            for name in ("league.cue", "league.bin"):
                archive.write(BUILD / "disc" / name, name)
    finally:
        if aside.exists():
            aside.rename(LOCAL)
            build()
    print(out, out.stat().st_size, hashlib.sha256(out.read_bytes()).hexdigest())


if __name__ == "__main__":
    sys.exit(main())
