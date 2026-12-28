"""Run in background Blender. Bake a shared diffuse atlas and an ambient-cube probe grid."""

import argparse
import json
import math
from pathlib import Path
import re
import sys

import bpy
import numpy as np
from mathutils import Vector


def vec4(x, y, z, w):
    return {"X": x, "Y": y, "Z": z, "W": w}


def write_json(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2, allow_nan=False) + "\n", encoding="utf-8")


def pipeline_for_bake(args):
    pipeline = json.loads(args.pipeline.read_text(encoding="utf-8-sig"))
    stages = {stage["Name"]: stage for stage in pipeline["Stages"]}
    geometry = stages.get("Geometry", {})
    lighting = stages.get("Lighting", {})
    velocity = next((texture for texture in pipeline["Textures"] if texture["Name"] == "Velocity"), {})
    if (geometry.get("Material") != "/materials/render/portable/gbuffer.mat"
            or not geometry.get("OverrideMaterial")
            or lighting.get("Material") != "/materials/render/portable/streamedIndirect.mat"
            or pipeline.get("Graph", {}).get("Enabled")
            or any(t["Name"] in ("BakedLightmap", "ProbeAtlas") for t in pipeline["Textures"])
            or velocity.get("Resource", {}).get("PixelType") != "RGBA_FLOAT"):
        raise ValueError("Expected a linear pipeline with stock deferred geometry, streamed lighting and RGBA_FLOAT velocity")
    pipeline["Name"] = args.name
    settings = pipeline.get("Settings", {}).get("Materials", {})
    for stage, name in ((geometry, "geometry"), (lighting, "indirect")):
        old = stage["Material"]
        stage["Material"] = f"/materials/render/baked/{name}.mat"
        if old in settings:
            settings[stage["Material"]] = settings[old]
    lighting["Uniforms"]["Velocity"] = "Velocity"
    return pipeline, lighting["Uniforms"]


def unwrap_static(objects, args):
    # Work on unique mesh data. Shared meshes at different locations need distinct atlas regions.
    bpy.ops.object.select_all(action="DESELECT")
    bpy.context.view_layer.objects.active = objects[0]
    for obj in objects:
        obj.select_set(True)
        obj.data = obj.data.copy()
        layers = obj.data.uv_layers
        if len(layers) != 1:
            raise ValueError("--unwrap expects meshes with exactly one existing UV layer")
        layers.new(name="LightmapUV")
        layers.active_index = 1
    bpy.ops.object.mode_set(mode="EDIT")
    try:
        bpy.ops.mesh.select_all(action="SELECT")
        if "FINISHED" not in bpy.ops.uv.smart_project(correct_aspect=False):
            raise RuntimeError("Failed to unwrap static geometry")
        if "FINISHED" not in bpy.ops.uv.pack_islands(
                margin_method="FRACTION", margin=(args.margin + 1) / args.size):
            raise RuntimeError("Failed to pack static geometry")
    finally:
        bpy.ops.object.mode_set(mode="OBJECT")
    for obj in objects:
        obj.data.uv_layers.active_index = 0
        obj.data.uv_layers[0].active_render = True
    model = args.output / "models" / f"{args.name}.glb"
    model.parent.mkdir(parents=True, exist_ok=True)
    result = bpy.ops.export_scene.gltf(filepath=str(model.resolve()), use_selection=True,
                                       export_format="GLB", export_animations=False, export_texcoords=True)
    if "FINISHED" not in result:
        raise RuntimeError("Failed to export UV2 mesh")


def bake(objects, width, height, uv_layer, margin, direct, environment=False):
    bpy.ops.object.select_all(action="DESELECT")
    bpy.context.view_layer.objects.active = objects[0]
    image = bpy.data.images.new("Baked diffuse", width, height, float_buffer=True, is_data=True)
    materials = set()
    for obj in objects:
        obj.select_set(True)
        if not obj.material_slots:
            obj.data.materials.append(bpy.data.materials.new("Diffuse"))
        for slot in obj.material_slots:
            if not slot.material:
                slot.material = bpy.data.materials.new("Diffuse")
            materials.add(slot.material)
    for material in materials:
        if material.node_tree is None:
            material.use_nodes = True
        tree = material.node_tree
        target = tree.nodes.new("ShaderNodeTexImage")
        target.image = image
        tree.nodes.active = target
    passes = {"INDIRECT", "DIRECT"} if direct else {"INDIRECT"}

    def render(pass_filter):
        result = bpy.ops.object.bake(type="DIFFUSE", pass_filter=pass_filter, uv_layer=uv_layer,
                                     use_clear=True, margin=margin, margin_type="EXTEND")
        if "FINISHED" not in result:
            raise RuntimeError(f"Cycles bake failed: {result}")
        pixels = np.empty(width * height * 4, dtype=np.float32)
        image.pixels.foreach_get(pixels)
        return pixels.reshape(height, width, 4)[:, :, :3]

    rgb = render(passes)
    if environment and not direct:
        # Cycles classifies sky visibility as direct. Restore it since the baked
        # diffuse term replaces runtime irradiance, keeping explicit lights live.
        lights = [obj for obj in bpy.context.scene.objects if obj.type == "LIGHT" and not obj.hide_render]
        for light in lights:
            light.hide_render = True
        try:
            rgb += render({"DIRECT"})
        finally:
            for light in lights:
                light.hide_render = False
    return rgb


def probe_mesh(args):
    # A submillimetre patch for each of the six directions. Disable ray visibility
    # so the samplers cannot shadow the scene or each other. Engine (x,y,z) -> Blender (x,-z,y).
    vertices, faces, pixels = [], [], []
    nx, ny, nz = args.grid
    normals = [(1, 0, 0), (-1, 0, 0), (0, 0, 1), (0, 0, -1), (0, -1, 0), (0, 1, 0)]
    corners = [(0, 0), (1, 0), (1, 1), (0, 1)]
    for face, direction in enumerate(normals):
        normal = Vector(direction)
        right = normal.orthogonal().normalized()
        up = normal.cross(right)
        for z in range(nz):
            for y in range(ny):
                for x in range(nx):
                    point = [a + b * i for a, b, i in zip(args.origin, args.spacing, (x, y, z))]
                    center = Vector((point[0], -point[2], point[1]))
                    faces.append(tuple(range(len(vertices), len(vertices) + 4)))
                    for u, v in corners:
                        vertices.append(center + 0.0005 * (normal + right * (2*u - 1) + up * (2*v - 1)))
                        pixels.append(((x + u) / nx, ((face * nz + z) * ny + y + v) / (6 * ny * nz)))
    mesh = bpy.data.meshes.new("Probe samples")
    mesh.from_pydata(vertices, [], faces)
    layer = mesh.uv_layers.new(name="ProbeUV")
    for loop, uv in zip(layer.uv, pixels, strict=True):
        loop.vector = uv
    obj = bpy.data.objects.new("Probe grid", mesh)
    bpy.context.scene.collection.objects.link(obj)
    obj.visible_shadow = obj.visible_glossy = obj.visible_diffuse = obj.visible_transmission = False
    return obj


def save_texture(args, pipeline, uniforms, binding, rgb):
    if not np.isfinite(rgb).all():
        raise ValueError(f"Non-finite {binding} result")
    height, width = rgb.shape[:2]
    prefix = f"textures/{args.name}/{binding}"
    virtual = f"{getattr(args, 'virtual_root', '')}/{prefix}"
    path = args.output / f"{prefix}.png"
    path.parent.mkdir(parents=True, exist_ok=True)
    scale = max(float(rgb.max()), 1e-6)
    # Store normalized linear RGB so the runtime can bilinearly interpolate probes.
    image = bpy.data.images.new(binding, width, height, alpha=True, is_data=True)
    rgba = np.ones((height, width, 4), dtype=np.float32)
    rgba[:, :, :3] = np.clip(rgb / scale, 0, 1)
    image.pixels.foreach_set(rgba.reshape(-1))
    image.file_format = "PNG"
    image.filepath_raw = str(path.resolve())
    image.save()
    resource = {"TexType": "TEXTURE_2D", "Width": width, "Height": height, "Channels": 4,
                "PixelType": "RGBA_INT", "MinFilter": "LINEAR", "MagFilter": "LINEAR",
                "UseMipmap": False, "WrapS": "CLAMP_TO_EDGE", "WrapT": "CLAMP_TO_EDGE"}
    write_json(args.output / f"{prefix}.texture", {**resource, "PathTexture": [f"{virtual}.png"]})
    pipeline["Textures"].append({"Name": binding, "Size": "FIXED", "Path": f"{virtual}.texture",
                                 "Scale": 1, "Resource": resource})
    uniforms[binding] = binding
    return scale


def validate(args):
    if not bpy.app.background:
        raise RuntimeError("Use a separate Blender background process")
    if not re.fullmatch(r"[A-Za-z0-9_-]+", args.name):
        raise ValueError("Use a simple asset name")
    if args.unwrap and not args.objects:
        raise ValueError("--unwrap requires --objects")
    if not args.objects and not args.grid:
        raise ValueError("Specify --objects and/or --grid")
    if not 16 <= args.size <= 8192 or args.samples < 1 or not 0 <= args.margin < args.size // 2:
        raise ValueError("Invalid atlas dimensions, sample count or margin")
    if args.grid and (len(args.grid) != 3 or min(args.grid) < 1 or math.prod(args.grid) > 32768 or
                      args.grid[0] > 4096 or 6 * args.grid[1] * args.grid[2] > 4096 or
                      min(args.spacing) <= 0 or not all(map(math.isfinite, args.spacing + args.origin)) or
                      not all(math.isfinite(o + s * n) for o, s, n in zip(args.origin, args.spacing, args.grid))):
        raise ValueError("Invalid probe grid or dimensions exceed the texture budget")
    destination = args.output / "renderPipeline" / f"{args.name}.json"
    if destination.resolve() == args.pipeline.resolve():
        raise ValueError("Choose a different destination from the source pipeline")
    return pipeline_for_bake(args)


def configure_cycles(samples):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = samples
    scene.cycles.use_denoising = False
    scene.render.bake.use_selected_to_active = False


def bake_maps(args, pipeline, uniforms, objects, uv_layer):
    environment = getattr(args, 'environment', False)
    if objects:
        print("[Stage] Baking lightmaps", flush=True)
        rgb = bake(objects, args.size, args.size, uv_layer, args.margin, args.direct, environment)
        scale = save_texture(args, pipeline, uniforms, "BakedLightmap", rgb)
        uniforms["data_UBOLightmapSettings"] = vec4(scale, 0, 0, 0)
    if args.grid:
        print("[Stage] Baking irradiance probes", flush=True)
        nx, ny, nz = args.grid
        rgb = bake([probe_mesh(args)], nx, 6 * ny * nz, "ProbeUV", 0, args.direct, environment)
        scale = save_texture(args, pipeline, uniforms, "ProbeAtlas", rgb)
        uniforms["data_UBOProbeCount"] = vec4(nx, ny, nz, scale)
        uniforms["data_UBOProbeOrigin"] = vec4(*args.origin, 0.15)
        uniforms["data_UBOProbeSpacing"] = vec4(*args.spacing, 0.0)
    # Bind a valid image even when the corresponding contribution is disabled by a zero scale.
    uniforms.setdefault("ProbeAtlas", "BakedLightmap")
    uniforms.setdefault("BakedLightmap", "ProbeAtlas")
    write_json(args.output / "renderPipeline" / f"{args.name}.json", pipeline)


def run(args):
    pipeline, uniforms = validate(args)
    configure_cycles(args.samples)
    scene = bpy.context.scene
    objects = []
    uv_layer = None
    if args.objects:
        objects = [scene.objects[name] for name in args.objects]
        if len(set(objects)) != len(objects) or any(obj.type != "MESH" or obj.find_armature() for obj in objects):
            raise ValueError("Expected distinct, static mesh objects")
        if args.unwrap:
            unwrap_static(objects, args)
        if any(len(obj.data.uv_layers) < 2 for obj in objects):
            raise ValueError("Every static mesh must provide a second UV layer")
        layers = {obj.data.uv_layers[1].name for obj in objects}
        if len(layers) != 1:
            raise ValueError("Use the same name for the second UV layer of each baked mesh")
        uv_layer = layers.pop()
    bake_maps(args, pipeline, uniforms, objects, uv_layer)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pipeline", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--name", required=True)
    parser.add_argument("--objects", nargs="+")
    parser.add_argument("--unwrap", action="store_true", help="Generate UV2 and export selected meshes to GLB")
    parser.add_argument("--grid", nargs=3, type=int)
    parser.add_argument("--origin", nargs=3, type=float, default=[0, 0, 0])
    parser.add_argument("--spacing", nargs=3, type=float, default=[1, 1, 1])
    parser.add_argument("--size", type=int, default=1024)
    parser.add_argument("--samples", type=int, default=64)
    parser.add_argument("--margin", type=int, default=4)
    parser.add_argument("--direct", action="store_true", help="Include static direct lights in the diffuse bake")
    run(parser.parse_args(sys.argv[sys.argv.index("--") + 1:]))
