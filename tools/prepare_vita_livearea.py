"""Resize user-supplied LiveArea artwork; requires Pillow, only for asset preparation.

The generated PNGs are checked in, so ordinary SDK/CI builds need no Pillow.
The port credit is native shell text in template.xml, never drawn here.
"""
import argparse
from pathlib import Path

from PIL import Image, ImageOps


def prepare(background, bubble, startup, output):
    contents = output / "livearea" / "contents"
    contents.mkdir(parents=True, exist_ok=True)
    with Image.open(background) as source:
        bg = ImageOps.fit(source.convert("RGB"), (840, 500), Image.Resampling.LANCZOS)
        bg.quantize(colors=256).save(contents / "bg.png", optimize=True)
    with Image.open(bubble) as source:
        icon = ImageOps.fit(source.convert("RGB"), (128, 128), Image.Resampling.LANCZOS)
        icon.quantize(colors=256).save(output / "icon0.png", optimize=True)
    with Image.open(startup) as source:
        # Preserve the full illustration and its alpha, rather than stretching
        # the characters or adding the example mockup's grey rectangle.
        image = ImageOps.contain(source.convert("RGBA"), (280, 158), Image.Resampling.LANCZOS)
        gate = Image.new("RGBA", (280, 158))
        gate.alpha_composite(image, ((280 - image.width) // 2, (158 - image.height) // 2))
        gate.quantize(colors=256, method=Image.Quantize.FASTOCTREE).save(contents / "startup.png", optimize=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("background", type=Path)
    p.add_argument("bubble", type=Path)
    p.add_argument("startup", type=Path)
    p.add_argument("--output", type=Path, default=Path("assets/vita"))
    a = p.parse_args()
    prepare(a.background, a.bubble, a.startup, a.output)
