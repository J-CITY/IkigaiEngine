"""Write each target's metadata alongside its images."""
import json
import math
from pathlib import Path
import shutil
import struct

from PIL import Image

from . import atlas, directional_rig, spine


def write_json(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2, allow_nan=False) + "\n", encoding="utf-8")


def write_view_table(metadata, stage, recipe):
    """Each row is an elevation ring. RGBA8 holds one little-endian float per texel."""
    views = metadata["views"]
    frames = metadata["frames"]
    if len(metadata["pages"]) != 1 or len(views) != len(frames):
        return
    page = metadata["pages"][0]
    rings = {}
    for frame in frames:
        view = views[frame["view"]]
        rings.setdefault(view["elevation"], []).append((view["yaw"] % 360, frame, view["pivot"]))
    count = len(next(iter(rings.values())))
    if max(2 + 8 * count, len(rings)) > recipe.max_size:
        return
    unit = metadata["worldWidth"] / metadata["size"][0]
    rows = []
    for elevation, ring in sorted(rings.items()):
        ring.sort(key=lambda item: item[0])
        first = ring[0][0]
        if len(ring) != count or any(abs(item[0] - first - index * 360 / count) > 1e-4 for index, item in enumerate(ring)):
            return
        row = [math.radians(elevation), math.radians(first)]
        for _, frame, pivot in ring:
            x, y, w, h = frame["rect"]
            ox, oy = frame["offset"]
            row.extend(((ox - pivot[0]) * unit, (pivot[1] - oy) * unit, w * unit, h * unit,
                        x / page["width"], 1 - y / page["height"], w / page["width"], -h / page["height"]))
        rows.append(struct.pack(f"<{len(row)}f", *row))
    # Runtime texture V=0 is the bottom row.
    filename = recipe.name + "_views.png"
    Image.frombytes("RGBA", (2 + 8 * count, len(rows)), b"".join(reversed(rows))).save(stage / filename)
    metadata["viewTable"] = filename


def export(recipe, output, manifest, cache, stage, packed):
    size = manifest["capture"]["resolution"]
    frames = manifest["frames"]
    if manifest["capture"]["mode"] == "static":
        frames = [dict(frame, duration=1 / recipe.fps) for frame in frames]
    metadata = dict(version=1, format=output.format, size=size, views=manifest["views"],
                    mode=manifest["capture"]["mode"], turnFps=recipe.fps, frames=[])
    if manifest["capture"]["mode"] == "static" and "worldWidth" in manifest:
        metadata["worldWidth"] = manifest["worldWidth"]
    instances = {layer["name"]: dict(source=layer["reuse"], bone=layer["bone"])
                 for layer in manifest["capture"].get("layers", []) if "reuse" in layer}
    if instances:
        metadata["instances"] = instances
    alternatives = {layer["name"]: layer["alternateOf"] for layer in manifest["capture"].get("layers", [])
                    if "alternateOf" in layer}
    if alternatives:
        metadata["alternatives"] = alternatives
    if output.format == "images":
        for frame in frames:
            for channel in atlas.channels(frame):
                shutil.copyfile(cache / frame[channel], stage / frame[channel])
            for filename in frame.get("layers", {}).values():
                shutil.copyfile(cache / filename, stage / filename)
        metadata["frames"] = frames
        return metadata

    grid = output.format == "grid"
    is_spine = output.format == "spine"
    rigid = recipe.capture["mode"] == "directional_rig"
    if rigid:
        metadata["slots"] = [name for name in manifest["views"][0]["order"] if name not in alternatives]
        pages, regions = atlas.packed_layout(frames, cache, recipe)
    elif is_spine and recipe.capture.get("layers"):
        metadata["slots"] = [layer["name"] for layer in recipe.capture["layers"]]
        frames = spine.layer_frames(frames, metadata["slots"])
        pages, regions = atlas.packed_layout(frames, cache, recipe)
    elif grid:
        pages, regions, dimensions = atlas.grid_layout(frames, size, recipe.max_size)
        metadata["grid"] = dimensions
    else:
        pages, regions = packed

    metadata["pages"] = []
    maps = {}
    if manifest["capture"].get("surfaceMaps") and not is_spine:
        maps = {channel: {f["image"]: f[channel] for f in frames}
                for channel in atlas.channels(frames[0]) if channel != "image"}
    padding = 0 if grid else recipe.padding
    for index, page in enumerate(pages):
        filename = recipe.name + (f"_{index}" if index else "") + ".png"
        pixels = atlas.render_page(page, cache, padding, is_spine)
        pixels.save(stage / filename)
        entry = dict(image=filename, width=page.width, height=page.height)
        for channel, sources in maps.items():
            entry[channel] = f"{Path(filename).stem}_{channel}.png"
            atlas.render_page(page, cache, padding, False, sources, channel == "selfShadow").save(stage / entry[channel])
        metadata["pages"].append(entry)

    for frame, region in zip(frames, regions, strict=True):
        frame = {key: value for key, value in frame.items() if key not in atlas.SURFACE_MAPS and key != "layers"}
        image = metadata["pages"][region.page]["image"]
        metadata["frames"].append(dict(frame, image=image, offset=list(region.crop[:2]),
                                       rect=[region.x, region.y, region.width, region.height]))

    if output.format in ("ikigai", "grid") and manifest["capture"].get("surfaceMaps") and "worldWidth" in metadata:
        write_view_table(metadata, stage, recipe)
    if output.format == "ikigai":
        for page in metadata["pages"]:
            filename = page["image"]
            rects = {frame["name"]: dict(zip("XYWH", frame["rect"], strict=True))
                     for frame in metadata["frames"] if frame["image"] == filename}
            write_json(stage / Path(filename).with_suffix(".atlas"),
                       {"Path": output.virtual_root + "/" + filename, "Files": rects})
    if is_spine:
        skeleton = directional_rig.skeleton(metadata) if rigid else spine.skeleton(metadata)
        write_json(stage / (recipe.name + ".json"), skeleton)
        if output.directional is not None:
            base, directions = directional_rig.directional_atlas(metadata, skeleton, output.directional)
            if output.texture_blend != 1:
                directions["textureBlend"] = output.texture_blend
            if output.slot_texture_blends:
                unknown = output.slot_texture_blends.keys() - {slot["name"] for slot in base["slots"]}
                if unknown:
                    raise ValueError(f"Unknown Spine slots in slotTextureBlends: {sorted(unknown)}")
                directions["slotTextureBlends"] = output.slot_texture_blends
            write_json(stage / (recipe.name + ".base.json"), base)
            write_json(stage / (recipe.name + ".directional.json"), directions)
        text = spine.atlas_text(metadata["pages"], metadata["frames"], size)
        (stage / (recipe.name + ".atlas")).write_text(text, encoding="utf-8")
    return metadata
