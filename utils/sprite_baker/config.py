"""Validate the recipe before starting Blender. Paths are relative to the recipe."""
from dataclasses import dataclass, field
import json
import math
from pathlib import Path
import re


def fields(value, allowed, context):
    if not isinstance(value, dict):
        raise ValueError(f"{context} must be an object")
    unknown = value.keys() - set(allowed.split())
    if unknown:
        raise ValueError(f"Unknown {context} fields: {sorted(unknown)}")
    return value


def number(value, label, low, high, *, integer=False):
    types = (int,) if integer else (int, float)
    if type(value) not in types or not low <= value <= high or not math.isfinite(value):
        raise ValueError(f"{label} must be {'an integer' if integer else 'a number'} in [{low}, {high}]")
    return value


def string(value, label):
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f"{label} must be a nonempty string")
    return value


def flag(value, label):
    if type(value) is not bool:
        raise ValueError(f"{label} must be true or false")
    return value


def identifier(value, label):
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]*", string(value, label)):
        raise ValueError(f"{label} must be a simple file name using letters, digits, - or _")
    return value


@dataclass(frozen=True)
class Output:
    format: str
    directory: Path
    virtual_root: str
    directional: dict | None = None
    texture_blend: float = 1.0
    slot_texture_blends: dict[str, float] = field(default_factory=dict)


@dataclass(frozen=True)
class Recipe:
    name: str
    capture: dict
    outputs: list[Output]
    max_size: int
    padding: int
    trim: bool
    deduplicate: bool
    fps: float


def source_path(path, *, required=True):
    path = path.resolve()
    if path.suffix.lower() not in (".blend", ".glb"):
        raise ValueError(f"Expected a .blend or .glb file: {path}")
    if required and not path.is_file():
        raise ValueError(f"Model not found: {path}")
    return path


def virtual_directory(directory):
    for parent in directory.parents:
        if parent.parent.name == "assets_packs" or (
            parent.parent.name == "assets" and parent.name in ("engine", "game")
        ):
            return "/" + directory.relative_to(parent).as_posix()
    return "/"


def clips(animation):
    mode = animation.get("mode", "static")
    if mode == "static":
        fields(animation, "mode frame action target", "animation")
        frame = number(animation.get("frame", 1), "frame", -1000000, 1000000, integer=True)
        entries = [dict(name="pose", start=frame, end=frame + 1,
                        action=animation.get("action"), target=animation.get("target"))]
    elif mode == "clips":
        fields(animation, "mode clips", "animation")
        entries = animation.get("clips")
    else:
        raise ValueError("animation.mode must be static, clips or directional_rig")
    if not isinstance(entries, list) or not entries:
        raise ValueError("Expected at least one animation clip")
    result = []
    names = set()
    for clip in entries:
        fields(clip, "name start end step action target", "clip")
        name = identifier(clip.get("name"), "clip.name")
        if name.casefold() in names:
            raise ValueError(f"Duplicate clip: {name}")
        names.add(name.casefold())
        start = number(clip.get("start"), "start", -1000000, 1000000, integer=True)
        end = number(clip.get("end"), "end (exclusive)", start + 1, 1000001, integer=True)
        step = number(clip.get("step", 1), "step", 1, 1000000, integer=True)
        action, target = clip.get("action"), clip.get("target")
        if action is not None:
            string(action, "action")
        if target is not None:
            string(target, "target")
            if not action:
                raise ValueError("target requires an action")
        result.append(dict(name=name, start=start, end=end, step=step, action=action, target=target))
    return mode, result


def layers(items, *, rigid=False):
    if not isinstance(items, list) or not items:
        raise ValueError("layers must be a nonempty array")
    names = set()
    assigned = set()
    for item in items:
        fields(item, "name objects bone reuse depthPoint alternateOf" if rigid else "name objects", "layer")
        if "depthPoint" in item:
            point = item["depthPoint"]
            if not isinstance(point, list) or len(point) != 3:
                raise ValueError("layer.depthPoint must be a Blender world-space [x, y, z]")
            for value in point:
                number(value, "layer.depthPoint", -1e9, 1e9)
        if rigid:
            string(item.get("bone"), "layer.bone")
        name = identifier(item.get("name"), "layer.name")
        if name.casefold() in names:
            raise ValueError(f"Duplicate layer name: {name}")
        names.add(name.casefold())
        objects = item.get("objects")
        if not isinstance(objects, list) or not objects:
            raise ValueError(f"Layer {name} needs a nonempty objects array")
        for obj in objects:
            string(obj, "layer object")
            if obj in assigned:
                raise ValueError(f"Object assigned more than once: {obj}")
            assigned.add(obj)
    originals = {item["name"] for item in items if "reuse" not in item}
    slots = {item["name"]: item.get("bone") for item in items if "alternateOf" not in item}
    bindings = set()
    for item in items:
        if "alternateOf" in item and slots.get(string(item["alternateOf"], "layer.alternateOf")) != item["bone"]:
            raise ValueError(f"Layer {item['name']} needs an original slot on the same bone")
        if "reuse" in item and string(item["reuse"], "layer.reuse") not in originals:
            raise ValueError(f"Layer {item['name']} must reuse an original layer")
        binding = item.get("reuse", item["name"]), item.get("bone")
        if binding in bindings:
            raise ValueError(f"Repeated image on the same bone: {binding}")
        bindings.add(binding)
    return items


def rig_settings(animation):
    fields(animation, "mode armature frame parents action", "directional_rig")
    armature = string(animation.get("armature"), "animation.armature")
    frame = number(animation.get("frame", 1), "animation.frame", -1000000, 1000000, integer=True)
    parents = animation.get("parents", {})
    if not isinstance(parents, dict):
        raise ValueError("animation.parents must map bone names to a parent bone or null")
    for child, parent in parents.items():
        string(child, "child bone")
        if parent is not None:
            string(parent, "parent bone")
    settings = dict(armature=armature, frame=frame, parents=parents)
    if "action" in animation:
        settings["action"] = string(animation["action"], "animation.action")
    return settings


def load(path, *, require_source=True):
    data = fields(json.loads(path.read_text(encoding="utf-8-sig")),
                  "version name source camera animation render atlas exports fps layers", "recipe")
    if type(data.get("version")) is not int or data["version"] != 1:
        raise ValueError("Expected recipe version 1")
    source = fields(data.get("source"), "path", "source")
    model = source_path(path.parent / string(source.get("path"), "source.path"), required=require_source)
    name = identifier(data.get("name", model.stem), "name")
    camera = fields(data.get("camera", {}), "directions elevations resolution yaw margin pivot", "camera")
    size = camera.get("resolution", [256, 256])
    if not isinstance(size, list) or len(size) != 2:
        raise ValueError("resolution must be [width, height]")
    for dimension in size:
        number(dimension, "resolution", 4, 16384, integer=True)
    elevations = camera.get("elevations", [0])
    if not isinstance(elevations, list) or not elevations:
        raise ValueError("elevations must be a nonempty list")
    for angle in elevations:
        number(angle, "elevation", -90, 90)
    pivot = camera.get("pivot", "bottom_center")
    if pivot not in ("bottom_center", "center", "origin"):
        raise ValueError("pivot must be bottom_center, center or origin")
    render = fields(data.get("render", {}), "samples lighting surfaceMaps selfShadow orm aoDistance materials", "render")
    lighting = render.get("lighting", "studio")
    if lighting not in ("studio", "scene"):
        raise ValueError("lighting must be studio or scene")
    animation = fields(data.get("animation", {}), "mode frame action target clips armature parents", "animation")
    rigid = animation.get("mode") == "directional_rig"
    mode, animations = ("directional_rig", []) if rigid else clips(animation)
    capture = dict(source=str(model), resolution=size, elevations=elevations, pivot=pivot,
                   directions=number(camera.get("directions", 1), "directions", 1, 4096, integer=True),
                   yaw=number(camera.get("yaw", 0), "yaw", -360, 360),
                   margin=number(camera.get("margin", 0.06), "margin", 0, 0.45),
                   samples=number(render.get("samples", 8), "samples", 1, 4096, integer=True),
                   lighting=lighting, mode=mode, clips=animations)
    orm = flag(render.get("orm", False), "render.orm")
    if flag(render.get("selfShadow", False), "render.selfShadow"):
        if capture["mode"] != "static":
            raise ValueError("render.selfShadow requires a static capture")
        capture["selfShadow"] = True
    if flag(render.get("surfaceMaps", False), "render.surfaceMaps") or orm or capture.get("selfShadow"):
        capture["surfaceMaps"] = True
    if orm:
        capture["orm"] = True
        if "aoDistance" in render:
            capture["aoDistance"] = number(render["aoDistance"], "render.aoDistance", 1e-9, 1e9)
        materials = render.get("materials", {})
        if not isinstance(materials, dict):
            raise ValueError("render.materials must be an object keyed by material name")
        for key, overrides in materials.items():
            string(key, "material name")
            fields(overrides, "roughness metallic", f"render.materials.{key}")
            for field, value in overrides.items():
                number(value, f"render.materials.{key}.{field}", 0, 1)
        capture["materials"] = materials
    elif "materials" in render or "aoDistance" in render:
        raise ValueError("render.materials and render.aoDistance require render.orm")
    if rigid:
        if capture.get("surfaceMaps"):
            raise ValueError("directional_rig exports unlit Spine regions. Disable surfaceMaps and orm.")
        capture["rig"] = rig_settings(animation)
        capture["layers"] = layers(data.get("layers"), rigid=True)
    elif "layers" in data:
        capture["layers"] = layers(data["layers"])
    atlas = fields(data.get("atlas", {}), "maxSize padding trim deduplicate", "atlas")
    exports = data.get("exports")
    if not isinstance(exports, list) or not exports:
        raise ValueError("Specify at least one export")
    outputs = []
    for item in exports:
        fields(item, "format output virtualRoot directional", "export")
        kind = item.get("format")
        if kind not in ("images", "grid", "ikigai", "spine"):
            raise ValueError(f"Unsupported export format: {kind}")
        if rigid and kind not in ("images", "spine"):
            raise ValueError("directional_rig supports images and spine exports")
        directory = (path.parent / string(item.get("output"), "output")).resolve()
        if any(directory == previous.directory for previous in outputs):
            raise ValueError(f"Use a separate directory for each format: {directory}")
        root = string(item.get("virtualRoot", virtual_directory(directory)), "virtualRoot")
        if not root.startswith("/") or ".." in root.split("/") or "\\" in root:
            raise ValueError("virtualRoot must be an absolute VFS directory")
        motion = None
        texture_blend = 1.0
        slot_texture_blends = {}
        if "directional" in item:
            if not rigid or kind != "spine":
                raise ValueError("export.directional requires a directional_rig Spine export")
            options = fields(item["directional"], "motion textureBlend slotTextureBlends", "export.directional")
            texture_blend = number(options.get("textureBlend", 1), "directional.textureBlend", 0, 1)
            overrides = options.get("slotTextureBlends", {})
            if not isinstance(overrides, dict):
                raise ValueError("directional.slotTextureBlends must map Spine slot names to weights")
            slot_texture_blends = {string(slot, "Spine slot"): number(weight, f"slotTextureBlends.{slot}", 0, 1)
                                   for slot, weight in overrides.items()}
            motion = {}
            if "motion" in options:
                filename = path.parent / string(options["motion"], "directional.motion")
                motion = fields(json.loads(filename.read_text(encoding="utf-8-sig")), "controls animations", "motion")
        outputs.append(Output(kind, directory, root.rstrip("/"), motion, texture_blend, slot_texture_blends))
    return Recipe(name, capture, outputs,
                  number(atlas.get("maxSize", 2048), "maxSize", 8, 16384, integer=True),
                  number(atlas.get("padding", 2), "padding", 0, 128, integer=True),
                  flag(atlas.get("trim", True), "trim"),
                  flag(atlas.get("deduplicate", True), "deduplicate"),
                  number(data.get("fps", 20), "fps", 1, 100))
