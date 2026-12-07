"""Inspect the original untrimmed frames and their timing."""
from collections import defaultdict
import math

from PIL import Image, ImageDraw


def preview_image(cache, frame):
    if "parts" not in frame:
        with Image.open(cache / frame["image"]) as image:
            return image.convert("RGBA")
    result = None
    for path, offset in frame["parts"]:
        with Image.open(cache / path) as image:
            if result is None:
                result = Image.new("RGBA", image.size)
            result.alpha_composite(image.convert("RGBA"), dest=offset)
    return result


def preview(manifest, cache, fps):
    output = cache / "preview"
    output.mkdir(exist_ok=True)
    mode = manifest["capture"]["mode"]
    static = mode in ("static", "directional_rig")
    groups = defaultdict(list)
    frames = manifest["frames"]
    if mode == "directional_rig":
        parts = {(f["view"], f["slot"]): f["image"] for f in frames}
        layers = {layer["name"]: layer for layer in manifest["capture"]["layers"]}
        frames = []
        for i, view in enumerate(manifest["views"]):
            heads = {bone["name"]: bone["head"] for bone in view["bones"]}
            images = []
            for slot in view["order"]:
                if "alternateOf" in layers[slot]:
                    continue
                source = layers[slot].get("reuse", slot)
                x, y = heads[layers[slot]["bone"]]
                sx, sy = heads[layers[source]["bone"]]
                images.append((parts[i, source], (round(x - sx), round(sy - y))))
            frames.append(dict(view=i, parts=images))
    for frame in frames:
        view = manifest["views"][frame["view"]]
        group = f"turn_{view['ring']}" if static else f"{frame['clip']}_v{frame['view']:03d}"
        groups[group].append(frame)
    for name, frames in groups.items():
        columns = min(8, len(frames))
        sheet = Image.new("RGB", (columns * 144, math.ceil(len(frames) / columns) * 164), "#202634")
        draw = ImageDraw.Draw(sheet)
        images = []
        durations = []
        elapsed = 0.0
        for index, frame in enumerate(frames):
            with preview_image(cache, frame) as image:
                image.thumbnail((512, 512), Image.Resampling.LANCZOS)
                background = Image.new("RGB", image.size, "#e7ebf0")
                background.paste(image, mask=image.getchannel("A"))
            images.append(background)
            duration = 1 / fps if static else frame["duration"]
            durations.append(round((elapsed + duration) * 1000) - round(elapsed * 1000))
            elapsed += duration
            thumb = background.copy()
            thumb.thumbnail((140, 140), Image.Resampling.LANCZOS)
            x, y = index % columns * 144, index // columns * 164
            sheet.paste(thumb, (x + (144 - thumb.width) // 2, y + (140 - thumb.height) // 2))
            yaw = manifest["views"][frame["view"]]["yaw"]
            draw.text((x + 6, y + 144), f"{yaw:g} deg" if static else str(frame["frame"]), fill="white")
        sheet.save(output / (name + ".png"))
        images[0].save(output / (name + ".webp"), save_all=True, append_images=images[1:],
                       duration=durations, loop=0, lossless=True)
    print(f"Preview: {output}")
