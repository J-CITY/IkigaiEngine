"""Spine 4.2 region attachments for whole sprites or synchronized object layers."""


def layer_frames(frames, slots):
    # Keep all attachments for a pose together, in setup draw order.
    return [dict(name=f"{frame['name']}.{slot}", slot=slot, image=frame["layers"][slot],
                 clip=frame["clip"], view=frame["view"], frame=frame["frame"], duration=frame["duration"])
            for frame in frames for slot in slots]


def skeleton(manifest):
    width, height = manifest["size"]
    static = manifest["mode"] == "static"
    slots = manifest.get("slots", ["sprite"])
    attachments = {slot: {} for slot in slots}
    animations = {}
    times = {}
    frames = manifest["frames"]
    for start in range(0, len(frames), len(slots)):
        pose = frames[start:start + len(slots)]
        frame = pose[0]
        view = manifest["views"][frame["view"]]
        pivot_x, pivot_y = view["pivot"]
        if static:
            clip = "turn" if view["ring"] == 0 else f"turn_{view['ring']}"
        else:
            clip = f"{frame['clip']}_v{frame['view']:03d}"
        time = times.get(clip, 0.0)
        timelines = animations.setdefault(clip, {"slots": {}})["slots"]
        for slot, part in zip(slots, pose, strict=True):
            name = part["name"]
            attachments[slot][name] = dict(width=width, height=height, x=width / 2 - pivot_x, y=pivot_y - height / 2)
            keys = timelines.setdefault(slot, {"attachment": []})["attachment"]
            keys.append(dict(time=round(time, 7), name=name))
        times[clip] = time + frame["duration"]
    for clip, animation in animations.items():
        # Close every slot at the same time, including fully occluded frames.
        for timeline in animation["slots"].values():
            keys = timeline["attachment"]
            keys.append(dict(time=round(times[clip], 7), name=keys[0]["name"]))
    return {
        "skeleton": {"spine": "4.2.0", "width": width, "height": height},
        "bones": [{"name": "root"}, {"name": "sprite", "parent": "root"}],
        "slots": [{"name": slot, "bone": "sprite", "attachment": next(iter(attachments[slot]))} for slot in slots],
        "skins": [{"name": "default", "attachments": attachments}],
        "animations": animations,
    }


def atlas_text(pages, frames, size):
    width, height = size
    lines = []
    for page in pages:
        lines.extend([page["image"], f"size: {page['width']}, {page['height']}",
                      "filter: Linear, Linear", "pma: true"])
        for frame in frames:
            if frame["image"] != page["image"]:
                continue
            x, y, w, h = frame["rect"]
            left, top = frame["offset"]
            bottom = height - top - h
            lines.extend([frame["name"], f"  bounds: {x}, {y}, {w}, {h}",
                          f"  offsets: {left}, {bottom}, {width}, {height}"])
        lines.append("")
    return "\n".join(lines)
