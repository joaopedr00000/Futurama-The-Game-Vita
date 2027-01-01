"""Optional local regression test: feed installed NTSC pixels to vita-texture."""
import mmap
from pathlib import Path
import re
import struct
import subprocess
import sys


def portrait_masks(path):
    with path.open("rb") as source, mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ) as image:
        directory = image[:struct.unpack_from("<I", image)[0]]
        names = set()
        for match in re.finditer(rb"head_mask[23]?\.nif\0", directory):
            name = match[0][:-1]
            names.add(name)
            size, start = struct.unpack_from("<II", directory, (match.end() + 3) & ~3)
            header = image.find(b"NiPixelData", start, start + size) + 11
            assert header >= start + 11
            info = struct.unpack_from("<15I", image, header)
            width, height = info[11:13]
            assert info[4:6] == (0xF000, 16) and width * height * 2 == info[14]
            assert header + 60 + info[14] <= start + size
            pixels = struct.unpack_from(f"<{width * height}H", image, header + 60)
            # A4R4G4B4, LEQUAL 64 writes depth. The rest passes the portrait.
            rows = {i // width for i, p in enumerate(pixels) if (p >> 12) * 17 > 64}
            assert rows == (set(range(32)) if name == b"head_mask.nif" else set())
        assert len(names) == 3
        print(f"{path.name}: portrait opening ends at HUD y=124")


def liquids(path):
    types = {b"Lava": 0, b"Slime": 1, b"Water": 2, b"Swamp": 4, b"Sand": 5, b"Alien": 6}
    pattern = rb"NiSourceTexture....(Sand|Swamp|Alien|Water|Slime|Lava)(Glow|Back|Fog|Shine|Top)\.tga"
    with path.open("rb") as source, mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ) as image:
        pending = {}
        for match in re.finditer(pattern, image, re.S):
            header = image.find(b"NiPixelData", match.end(), match.end() + 64) + 11
            assert header >= match.end() + 11
            length = struct.unpack_from("<I", image, header + 56)[0]
            assert length <= 256 * 256 * 2
            record = image[header:header + 60 + length]
            kind = types[match[1]]
            if match[2] == b"Back":
                yield kind, pending.pop(kind) + record
            else:
                assert kind not in pending
                pending[kind] = record
        assert not pending


if __name__ == "__main__":
    game = Path(sys.argv[1])
    for archive in ("SysNTSC.img", "FutNTSC02.img"):
        portrait_masks(game / archive)
    pairs = list(liquids(game / "FutNTSC01.img"))
    assert sorted(kind for kind, _ in pairs) == [0, 0, 0, 0, 1, 1, 2, 4, 5, 5, 6]
    subprocess.run([*sys.argv[2:], "--ntsc", *(str(kind) for kind, _ in pairs)],
                   input=b"".join(data for _, data in pairs), check=True)
