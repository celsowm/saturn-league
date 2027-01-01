"""Rewrite the disc image as data track 1 followed by one CD-DA track per file.

The first audio track is the menu theme; the rest are match songs."""
import sys
from pathlib import Path

PREGAP = 150


def msf(sectors):
    return f"{sectors//4500:02d}:{sectors//75%60:02d}:{sectors%75:02d}"


def main():
    library, iso, image, cue, *tracks = map(Path, sys.argv[1:])
    sys.path.insert(0, str(library))
    from iso_to_raw import ISO_SECTOR_BYTES, RAW_SECTOR_BYTES, encode_mode1_sector

    data = iso.read_bytes()
    if not data or len(data) % ISO_SECTOR_BYTES:
        raise SystemExit("The ISO must hold whole sectors")
    sectors = len(data) // ISO_SECTOR_BYTES
    sheet = [f'FILE "{image.name}" BINARY', "  TRACK 01 MODE1/2352", "    INDEX 01 00:00:00"]
    with image.open("wb") as raw:
        for lba in range(sectors):
            raw.write(encode_mode1_sector(lba, data[lba*ISO_SECTOR_BYTES:(lba+1)*ISO_SECTOR_BYTES]))
        for number, track in enumerate(tracks, 2):
            audio = track.read_bytes()
            if not audio or len(audio) % RAW_SECTOR_BYTES:
                raise SystemExit(f"{track} must hold whole CD-DA sectors")
            sheet.append(f"  TRACK {number:02d} AUDIO")
            if number == 2:
                # Only the change from data to audio needs a pregap.
                sheet.append(f"    INDEX 00 {msf(sectors)}")
                raw.write(bytes(PREGAP * RAW_SECTOR_BYTES))
                sectors += PREGAP
            sheet.append(f"    INDEX 01 {msf(sectors)}")
            raw.write(audio)
            sectors += len(audio) // RAW_SECTOR_BYTES
    cue.write_text("\n".join(sheet) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
