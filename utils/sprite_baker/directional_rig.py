"""Convert orthographic rest projections into Spine bones, skins and setup poses."""
import math


def relative(point, origin, angle):
    """Express a projected point in the local coordinates of a rotated bone."""
    x, y = point[0] - origin[0], point[1] - origin[1]
    c, s = math.cos(angle), math.sin(angle)
    return x * c + y * s, y * c - x * s


def degrees(angle):
    return math.remainder(math.degrees(angle), 360.0)


def project_bones(view, root):
    world = {None: ((0.0, 0.0), 0.0)}
    local = {}
    for bone in view["bones"]:
        name, parent = bone["name"], bone["parent"]
        head, tail = bone["head"], bone["tail"]
        origin, parent_angle = world[parent]
        dx, dy = tail[0] - head[0], tail[1] - head[1]
        length = math.hypot(dx, dy)
        # A bone pointing into the camera has no stable projected direction.
        angle = math.atan2(dy, dx) if length > 0.001 else parent_angle
        x, y = relative(head, origin, parent_angle)
        local[name] = dict(name=name, parent=parent or root, x=x, y=y,
                           rotation=degrees(angle - parent_angle), length=length)
        world[name] = head, angle
    return local, world


def skeleton(manifest):
    width, height = manifest["size"]
    views = manifest["views"]
    parts = {(f["view"], f["slot"]): f for f in manifest["frames"]}
    alternatives = manifest.get("alternatives", {})
    layers = views[0]["order"]
    order = [name for name in layers if name not in alternatives]
    names = {b["name"] for b in views[0]["bones"]}
    root = "root"
    while root in names:
        root = "_" + root
    setup, _ = project_bones(views[0], root)
    instances = manifest.get("instances", {})
    sources = {name: instances[name]["source"] if name in instances else name for name in layers}
    joints = {name: instances[name]["bone"] if name in instances else parts[0, name]["bone"] for name in layers}
    slots = [dict(name=slot, bone=joints[slot], attachment=slot) for slot in order]
    skins = []
    poses = {}
    for index, view in enumerate(views):
        local, world = project_bones(view, root)
        pivot_x, pivot_y = view["pivot"]
        center = width / 2 - pivot_x, pivot_y - height / 2
        attachments = {slot: {} for slot in order}
        for name in layers:
            frame = parts[index, sources[name]]
            # Reused geometry is a translated copy. Keep the original image's
            # pivot offset but express it in the destination bone's axes.
            head, _ = world[frame["bone"]]
            _, angle = world[joints[name]]
            x, y = relative(center, head, angle)
            # The image was rendered in camera axes. Undo the bind rotation
            # locally so subsequent bone edits rotate about the projected joint.
            region = dict(path=frame["name"], width=width, height=height,
                          x=x, y=y, rotation=degrees(-angle))
            attachments[alternatives.get(name, name)][name] = region
        skins.append(dict(name=view["skin"], attachments=attachments))

        # Skins change attachments only. A single key per bone restores the
        # projected joints for that view, independently of any authored motion.
        bones = {}
        for name, bone in local.items():
            base = setup[name]
            bones[name] = {
                "translate": [dict(time=0, x=bone["x"] - base["x"], y=bone["y"] - base["y"])],
                "rotate": [dict(time=0, value=math.remainder(bone["rotation"] - base["rotation"], 360.0))],
            }
        visible = [name for name in view["order"] if name not in alternatives]
        positions = {slot: i for i, slot in enumerate(visible)}
        offsets = [dict(slot=slot, offset=positions[slot] - i) for i, slot in enumerate(order)
                   if positions[slot] != i]
        poses[view["pose"]] = dict(bones=bones, drawOrder=[dict(time=0, offsets=offsets)])

    return {
        "skeleton": {"spine": "4.2.0", "images": "./images/", "width": width, "height": height},
        "bones": [dict(name=root), *setup.values()],
        "slots": slots,
        "skins": skins,
        "animations": poses,
    }


def directional_atlas(manifest, skeleton, motion):
    """Keep ordinary Spine timelines separate from the per-image view library."""
    width, height = manifest["size"]
    bones = list(skeleton["bones"])
    root = bones[0]["name"]
    names = {bone["name"] for bone in bones}
    controls = []
    mapping = motion.get("controls", {})
    if not isinstance(mapping, dict):
        raise ValueError("motion.controls must map joint names to yaw and/or pitch bones")
    helpers = set()
    for name, axes in mapping.items():
        if name == root or name not in names or not isinstance(axes, dict) or not axes or axes.keys() - {"yaw", "pitch"}:
            raise ValueError(f"Invalid motion control for {name!r}")
        for helper in axes.values():
            if not isinstance(helper, str) or not helper.strip() or helper in names:
                raise ValueError(f"Invalid control bone {helper!r}")
            if helper not in helpers:
                helpers.add(helper)
                bones.append(dict(name=helper, parent=root))
        controls.append(dict(bone=name, yaw=axes.get("yaw", ""), pitch=axes.get("pitch", "")))
    animations = motion.get("animations", {})
    if not isinstance(animations, dict):
        raise ValueError("motion.animations must be a Spine animations object")
    for name, animation in animations.items():
        if not isinstance(animation, dict) or not isinstance(animation.get("bones", {}), dict):
            raise ValueError(f"Invalid Spine animation {name!r}")
        if unknown := animation.get("bones", {}).keys() - names - helpers:
            raise ValueError(f"Unknown animation bones in {name!r}: {sorted(unknown)}")

    default = skeleton["skins"][0]
    base = dict(skeleton, bones=bones, skins=[default], animations=animations)
    views = []
    for view, skin in zip(manifest["views"], skeleton["skins"], strict=True):
        if "depth" not in view:
            raise ValueError("DirectionalAtlas needs joint and part depths. Run bake again.")
        local, world = project_bones(view, root)
        joints = []
        for joint in view["bones"]:
            name = joint["name"]
            transform = local[name]
            joints.append(dict(name=name, parent=transform["parent"], x=transform["x"], y=transform["y"],
                               angle=degrees(world[name][1]), depth=joint["depth"]))
        parts = []
        for slot in skeleton["slots"]:
            name = slot["name"]
            for key, original in default["attachments"][name].items():
                image = skin["attachments"][name][key]
                parts.append(dict(source=original["path"], bone=slot["bone"], region=image["path"],
                                  x=image["x"], y=image["y"], rotation=image["rotation"], depth=view["depth"][key]))
        views.append(dict(yaw=view["yaw"], elevation=view["elevation"], bones=joints, parts=parts))
    return base, dict(version=1, width=width, height=height, controls=controls, views=views)
