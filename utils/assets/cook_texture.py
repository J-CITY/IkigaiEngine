"""Cook independent bottom-up RGBA8 levels for a streamed .texture resource."""

import argparse
import json
from pathlib import Path

from PIL import Image


def cook(source: Path, output: Path, root: Path, floor: int = 128, repeat: bool = False) -> None:
    output = output.resolve()
    root = root.resolve()
    if output.suffix != ".texture" or not output.is_relative_to(root) or output == source.resolve():
        raise ValueError("output must be a .texture descriptor inside the specified VFS root")
    if floor < 1 or floor > 16384:
        raise ValueError("floor must be in [1, 16384]")
    with Image.open(source) as original:
        if max(original.size) > 16384 or original.mode in {"I", "F", "I;16"}:
            raise ValueError("expected an 8-bit image up to 16384 pixels per dimension")
        image = original.convert("RGBA")

    paths = []
    descriptor = {
        "Width": image.width,
        "Height": image.height,
        "Channels": 4,
        "StreamMips": paths,
    }
    if repeat:
        descriptor.update(WrapS="REPEAT", WrapT="REPEAT")
    output.parent.mkdir(parents=True, exist_ok=True)
    while True:
        level = output.with_suffix(f".mip{len(paths)}.rgba8")
        if level.resolve() == source.resolve() or level.is_symlink():
            raise ValueError(f"cannot write mip to {level}")
        level.write_bytes(image.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes())
        paths.append("/" + level.relative_to(root).as_posix())
        if max(image.size) <= floor:
            break
        size = tuple(max(1, dimension // 2) for dimension in image.size)
        # Keep channels independent for packed material maps, even when alpha is zero.
        image = Image.merge("RGBA", [band.resize(size, Image.Resampling.BOX) for band in image.split()])
    output.write_text(json.dumps(descriptor, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path, help="Destination .texture descriptor")
    parser.add_argument("--root", type=Path, required=True, help="Content directory mounted at /")
    parser.add_argument("--floor", type=int, default=128, help="Largest edge of the initial mip")
    parser.add_argument("--repeat", action="store_true", help="Set both wrap axes to REPEAT")
    args = parser.parse_args()
    try:
        cook(args.source, args.output, args.root, args.floor, args.repeat)
    except (ValueError, OSError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
