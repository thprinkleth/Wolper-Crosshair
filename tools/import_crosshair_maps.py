"""Compresses Paladins map images into crosshair preview backgrounds.

Reads map images from a source directory and writes a palette PNG for each to
assets/maps/<Key>.png. A source file may use the
map key (FrogIsle.jpg) or the wiki loading-screen name (Loading_Isle.png).
Images keep their full frame; the menu crops the preview at draw time.

Requires Pillow: python -m pip install Pillow
"""

import argparse
import io
from pathlib import Path

from PIL import Image

# Map key used by CrosshairBackgrounds -> wiki loading-screen file name.
MAPS = {
    "AscensionPeak": "Loading_AscensionPeak",
    "Bazaar": "Loading_Bazaar",
    "Brightmarsh": "Loading_Atrium",
    "FrogIsle": "Loading_Isle",
    "JaguarFalls": "Loading_Jaguar_Falls",
    "SerpentBeach": "Loading_BeachV2",
    "StoneKeep": "Loading_Castle",
}
READABLE = {".png", ".jpg", ".jpeg", ".bmp", ".webp"}


def find_source(directory: Path, key: str) -> Path | None:
    names = {key.lower(), MAPS[key].lower()}
    candidates = [
        path
        for path in directory.iterdir()
        if path.is_file()
        and path.suffix.lower() in READABLE
        and path.stem.replace(" ", "_").lower() in names
    ]
    # Prefer the largest file when a map is present in several formats.
    return max(candidates, key=lambda path: path.stat().st_size, default=None)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", type=Path, help="directory holding the map images")
    # The preview column is about 250 px wide, so 560 px stays sharp at high DPI.
    parser.add_argument("--width", type=int, default=560, help="maximum output width; never upscales (default 560)")
    parser.add_argument("--colors", type=int, default=256, help="palette size, or 0 for full color (default 256)")
    arguments = parser.parse_args()

    output = Path(__file__).resolve().parent.parent / "assets" / "maps"
    output.mkdir(parents=True, exist_ok=True)

    for key in MAPS:
        source = find_source(arguments.source, key)
        if source is None:
            print(f"warning: missing {key} ({MAPS[key]})")
            continue

        image = Image.open(source).convert("RGB")
        if image.width > arguments.width:
            image = image.resize((arguments.width, round(image.height * arguments.width / image.width)), Image.LANCZOS)
        if arguments.colors > 0:
            image = image.quantize(arguments.colors, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.FLOYDSTEINBERG)

        buffer = io.BytesIO()
        image.save(buffer, "PNG", optimize=True)
        destination = output / f"{key}.png"
        destination.write_bytes(buffer.getvalue())
        print(f"{key:<14} {image.width}x{image.height} {len(buffer.getvalue()) // 1024:>5} KiB  <- {source.name}")


if __name__ == "__main__":
    main()
