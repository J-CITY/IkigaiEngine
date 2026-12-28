"""Bake an Ikigai editor snapshot in a fresh background Blender process."""
import argparse
import json
import math
from pathlib import Path
import re
import struct
import sys

import bpy
from mathutils import Matrix, Quaternion, Vector
import numpy as np

# The editor runs this tool from a disposable job directory.
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import bake_indirect as indirect
import bake_reflection_probe as reflection


# Ikigai is Y-up. Preserve handedness and world units for both mesh and light data.
TO_BLENDER = Matrix(((1, 0, 0), (0, 0, -1), (0, 1, 0)))
UV_NAME = "LightmapUV"


def stage(message):
    print(f"[Stage] {message}", flush=True)


def vector(value, axes="XYZ"):
    result = tuple(value[axis] for axis in axes)
    if not all(map(math.isfinite, result)):
        raise ValueError(f"Expected finite {axes} coordinates")
    return result


def selected(items, ids, kind):
    by_id = {item["Id"]: item for item in items}
    if len(by_id) != len(items) or len(set(ids)) != len(ids):
        raise ValueError(f"Duplicate {kind} IDs")
    for key in ids:
        if type(key) is not int or key not in by_id:
            raise ValueError(f"Unknown {kind} {key}")
        yield by_id[key]


def local_file(folder, name):
    path = folder / name
    if path.resolve().parent != folder or path.name != name or not path.is_file():
        raise ValueError(f"Missing or invalid snapshot file {name}")
    return path


def surface(folder, part):
    albedo = vector(part["Albedo"])
    emission = vector(part["Emission"])
    material = bpy.data.materials.new(part["Material"] or "Diffuse")
    if material.node_tree is None:
        material.use_nodes = True
    nodes = material.node_tree.nodes
    links = material.node_tree.links
    nodes.clear()
    diffuse = nodes.new("ShaderNodeBsdfDiffuse")
    diffuse.inputs["Color"].default_value = (*albedo, 1)
    if part.get("Texture"):
        image = nodes.new("ShaderNodeTexImage")
        image.image = bpy.data.images.load(str(local_file(folder, part["Texture"])), check_existing=True)
        mapping = nodes.new("ShaderNodeMapping")
        mapping.inputs["Scale"].default_value = (*vector(part["Tiling"], "XY"), 1)
        mapping.inputs["Location"].default_value = (*vector(part["Offset"], "XY"), 0)
        uv = nodes.new("ShaderNodeUVMap")
        uv.uv_map = "UVMap"
        links.new(uv.outputs["UV"], mapping.inputs["Vector"])
        links.new(mapping.outputs["Vector"], image.inputs["Vector"])
        multiply = nodes.new("ShaderNodeMixRGB")
        multiply.blend_type = "MULTIPLY"
        multiply.inputs[0].default_value = 1
        multiply.inputs[1].default_value = (*albedo, 1)
        links.new(image.outputs["Color"], multiply.inputs[2])
        links.new(multiply.outputs["Color"], diffuse.inputs["Color"])
    shader = diffuse.outputs[0]
    if any(emission):
        emitter = nodes.new("ShaderNodeEmission")
        emitter.inputs["Color"].default_value = (*emission, 1)
        add = nodes.new("ShaderNodeAddShader")
        links.new(shader, add.inputs[0])
        links.new(emitter.outputs[0], add.inputs[1])
        shader = add.outputs[0]
    output = nodes.new("ShaderNodeOutputMaterial")
    links.new(shader, output.inputs["Surface"])
    return material


def read_mesh(folder, part):
    path = local_file(folder, part["File"])
    count, indices = part["Vertices"], part["Indices"]
    if (type(count) is not int or type(indices) is not int or count < 3 or indices < 3
            or indices % 3 or path.stat().st_size != count * 40 + indices * 4):
        raise ValueError(f"Invalid geometry size in {path.name}")
    with path.open("rb") as stream:
        vertices = np.fromfile(stream, dtype="<f4", count=count * 10).reshape(count, 10)
        faces = np.fromfile(stream, dtype="<u4", count=indices).reshape(-1, 3)
    if not np.isfinite(vertices).all() or faces.max() >= count:
        raise ValueError(f"Invalid vertices or triangle indices in {path.name}")
    return vertices, faces


def build_object(folder, item, lightmaps, unwrap):
    excluded = item["Excluded"] or (item.get("LightmapExcluded") if lightmaps else "")
    if excluded or not item["Meshes"]:
        raise ValueError(f"Cannot bake {item['Name']} ({item['Id']}) with {excluded or 'no meshes'}")
    x, y, z, w = vector(item["Rotation"], "XYZW")
    rotation = Quaternion((w, x, y, z))
    scale = vector(item["Scale"])
    if rotation.magnitude < 1e-6 or min(map(abs, scale)) < 1e-8:
        raise ValueError(f"Invalid transform for {item['Name']} ({item['Id']})")
    transform = Matrix.LocRotScale(vector(item["Position"]), rotation.normalized(), scale)
    basis = TO_BLENDER.to_4x4()
    world = basis @ transform @ basis.inverted()
    objects = []
    for part in item["Meshes"]:
        if type(part["Slot"]) is not int or not 0 <= part["Slot"] < 255:
            raise ValueError(f"Invalid material slot for {item['Name']}")
        vertices, faces = read_mesh(folder, part)
        name = Path(part["File"]).stem
        mesh = bpy.data.meshes.new(name)
        positions = vertices[:, :3] @ np.asarray(TO_BLENDER).T
        mesh.from_pydata(positions.tolist(), [], faces.tolist())
        mesh.materials.append(surface(folder, part))
        mesh.polygons.foreach_set("use_smooth", np.ones(len(faces), dtype=np.bool_))
        normals = vertices[:, 3:6] @ np.asarray(TO_BLENDER).T
        mesh.normals_split_custom_set_from_vertices(normals.tolist())
        primary = mesh.uv_layers.new(name="UVMap")
        primary.uv.foreach_set("vector", vertices[faces, 6:8].astype(np.float32).ravel())
        if lightmaps:
            layer = mesh.uv_layers.new(name=UV_NAME)
            mesh.uv_layers.active_index = 1
            if not unwrap:
                if not part["HasUv2"]:
                    raise ValueError(f"{item['Name']} ({item['Id']}) needs UV2 or automatic unwrap")
                layer.uv.foreach_set("vector", vertices[faces, 8:10].astype(np.float32).ravel())
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.scene.collection.objects.link(obj)
        obj.matrix_world = world
        objects.append(obj)
    return objects


def add_lights(scene, snapshot):
    # AmbientLight is added as a separate term by the runtime lighting pass.
    if scene.world is None:
        scene.world = bpy.data.worlds.new("Sky")
    if scene.world.node_tree is None:
        scene.world.use_nodes = True
    world = scene.world.node_tree.nodes["Background"]
    world.inputs["Color"].default_value = (*vector(snapshot["World"]), 1)
    world.inputs["Strength"].default_value = 1
    kinds = {"Point": "POINT", "Spot": "SPOT", "Sun": "SUN", "Rect": "AREA"}
    for item in snapshot["Lights"]:
        kind = item["Type"]
        if kind == "Ambient":
            continue
        light = bpy.data.lights.new(item["Name"], kinds[kind])
        light.color = vector(item["Color"])
        strength = item["Intensity"]
        if not math.isfinite(strength) or strength < 0:
            raise ValueError(f"Invalid intensity for {item['Name']}")
        # Point and spot radiance in the engine is per steradian. Cycles takes total power.
        light.energy = strength * (4 * math.pi if kind in ("Point", "Spot") else 1)
        if kind == "Spot":
            angle = item["Angle"]
            if not 0 < angle <= math.pi:
                raise ValueError(f"Invalid cone for {item['Name']}")
            light.spot_size = angle
        if kind == "Rect":
            if not all(math.isfinite(item[key]) and item[key] > 0 for key in ("Width", "Height")):
                raise ValueError(f"Invalid emitter size for {item['Name']}")
            light.shape = "RECTANGLE"
            light.size = item["Width"]
            light.size_y = item["Height"]
        obj = bpy.data.objects.new(item["Name"], light)
        scene.collection.objects.link(obj)
        obj.location = TO_BLENDER @ Vector(vector(item["Position"]))
        if kind != "Point":
            direction = TO_BLENDER @ Vector(vector(item["Direction"]))
            if direction.length < 1e-6:
                raise ValueError(f"Invalid direction for {item['Name']}")
            obj.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
            if kind == "Rect":
                right = TO_BLENDER @ Vector(vector(item["Right"]))
                normal = -direction.normalized()
                up = normal.cross(right)
                if up.length < 1e-6:
                    raise ValueError(f"Invalid orientation for {item['Name']}")
                up.normalize()
                obj.rotation_euler = Matrix((up.cross(normal), up, normal)).transposed().to_euler()


def unwrap_meshes(objects, margin):
    bpy.ops.object.select_all(action="DESELECT")
    bpy.context.view_layer.objects.active = objects[0]
    for obj in objects:
        obj.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    try:
        bpy.ops.mesh.select_all(action="SELECT")
        if "FINISHED" not in bpy.ops.uv.smart_project(correct_aspect=False):
            raise RuntimeError("Failed to unwrap mesh")
        # Bounding boxes avoid costly exact polygon packing for a full scene.
        if "FINISHED" not in bpy.ops.uv.pack_islands(
                shape_method="AABB", margin_method="FRACTION", margin=margin):
            raise RuntimeError("Failed to pack UV islands")
    finally:
        bpy.ops.object.mode_set(mode="OBJECT")


def uv_triangles(mesh):
    uv = np.empty(len(mesh.loops) * 2, np.float32)
    mesh.uv_layers[UV_NAME].uv.foreach_get("vector", uv)
    return uv.reshape(-1, 3, 2)


def validate_uv(triangles, name):
    """Check positive-area intersections. Shared edges and vertices are valid."""
    if not np.isfinite(triangles).all() or triangles.min() < 0 or triangles.max() > 1:
        raise ValueError(f"{name} has UV2 outside [0, 1]")
    points = triangles.astype(np.float64)
    edges = np.roll(points, -1, axis=1) - points
    area = edges[:, 0, 0] * edges[:, 1, 1] - edges[:, 0, 1] * edges[:, 1, 0]
    if np.any(area == 0):
        raise ValueError(f"{name} has a degenerate UV2 triangle")
    # The interior of each triangle is the intersection of its three half planes.
    normals = np.stack((-edges[:, :, 1], edges[:, :, 0]), axis=2) * np.sign(area)[:, None, None]
    low, high = points.min(axis=1), points.max(axis=1)
    # Broad phase in UV space. A shared border alone is never an overlap.
    resolution = min(128, math.isqrt(len(points)))
    first = np.floor(low * resolution).astype(int)
    last = np.ceil(high * resolution).astype(int)
    cells = {}
    for index, ((x0, y0), (x1, y1)) in enumerate(zip(first, last, strict=True)):
        candidates = set()
        for x in range(x0, x1):
            for y in range(y0, y1):
                cell = cells.setdefault((x, y), [])
                candidates.update(cell)
                cell.append(index)
        for other in candidates:
            if (high[other, 0] <= low[index, 0] or high[index, 0] <= low[other, 0]
                    or high[other, 1] <= low[index, 1] or high[index, 1] <= low[other, 1]):
                continue
            # A separating edge of either triangle rules out positive-area overlap.
            for a, b in ((index, other), (other, index)):
                distances = ((points[b] - points[a, :, None]) * normals[a, :, None]).sum(axis=2)
                if np.any(distances.max(axis=1) <= 0):
                    break
            else:
                raise ValueError(f"{name} has overlapping UV2 triangles {index} and {other}")


def export_model(folder, path, item, objects):
    """GLB with engine-local positions, explicit material indices and per-corner UV seams."""
    data = bytearray()
    views, accessors, primitives = [], [], []

    def accessor(values, kind, component, target):
        view = len(views)
        views.append({"buffer": 0, "byteOffset": len(data), "byteLength": values.nbytes, "target": target})
        data.extend(values.tobytes())
        entry = {"bufferView": view, "type": kind, "componentType": component, "count": len(values)}
        if target == 34962 and kind == "VEC3":
            entry.update(min=values.min(axis=0).tolist(), max=values.max(axis=0).tolist())
        accessors.append(entry)
        return len(accessors) - 1

    slots = {}
    for obj, part in zip(objects, item["Meshes"], strict=True):
        vertices, faces = read_mesh(folder, part)
        # The glTF importer and aiProcess_FlipUVs each invert V. Store the engine UV directly.
        corners = np.column_stack((faces.ravel(), uv_triangles(obj.data).reshape(-1, 2)))
        unique, indices = np.unique(corners, axis=0, return_inverse=True)
        local = vertices[unique[:, 0].astype(np.intp)]
        attributes = {}
        for name, values in (("POSITION", local[:, :3]), ("NORMAL", local[:, 3:6]),
                             ("TEXCOORD_0", local[:, 6:8]), ("TEXCOORD_1", unique[:, 1:])):
            attributes[name] = accessor(values.astype("<f4"), f"VEC{values.shape[1]}", 5126, 34962)
        slot = part["Slot"]
        slots[slot] = part["Material"]
        primitives.append({"attributes": attributes, "indices": accessor(indices.ravel().astype("<u4"), "SCALAR", 5125, 34963),
                           "material": slot})
    gltf = {
        "asset": {"version": "2.0", "generator": "Ikigai Lighting Bake"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": primitives}],
        "materials": [{"name": slots.get(i, f"Slot{i}")} for i in range(max(slots) + 1)],
        "buffers": [{"byteLength": len(data)}], "bufferViews": views, "accessors": accessors,
    }
    header = json.dumps(gltf, separators=(",", ":"), allow_nan=False).encode("utf-8")
    header += b" " * (-len(header) % 4)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as out:
        out.write(struct.pack("<4sII", b"glTF", 2, 28 + len(header) + len(data)))
        out.write(struct.pack("<I4s", len(header), b"JSON"))
        out.write(header)
        out.write(struct.pack("<I4s", len(data), b"BIN\0"))
        out.write(data)


def prepare_lightmaps(args, folder, items, validate_only):
    # Pack each object once, even when several objects share a mesh. Keep a gutter on both sides.
    columns = math.ceil(math.sqrt(len(items)))
    rows = math.ceil(len(items) / columns)
    padding = (args.margin + 1) / args.size
    size = np.array((1 / columns, 1 / rows))
    scale = size - 2 * padding
    if scale.min() * args.size < 2:
        raise ValueError("Increase atlas size or reduce margin and object count")
    bindings = []
    for index, (item, objects) in enumerate(items):
        name = f"{item['Name']} ({item['Id']})"
        if args.unwrap:
            unwrap_meshes(objects, padding / scale.min())
            for obj in objects:
                uv = uv_triangles(obj.data)
                if uv.min() < -1e-5 or uv.max() > 1 + 1e-5:
                    raise ValueError(f"Increase atlas size or reduce UV padding for {name}")
                obj.data.uv_layers[UV_NAME].uv.foreach_set("vector", np.clip(uv, 0, 1).ravel())
        validate_uv(np.concatenate([uv_triangles(obj.data) for obj in objects]), name)
        model = ""
        if args.unwrap:
            relative = f"models/{item['Id']}.glb"
            if not validate_only:
                export_model(folder, args.output / relative, item, objects)
            model = f"{args.virtual_root}/{relative}"
        offset = size * (index % columns, index // columns) + padding
        for obj in objects:
            uv = uv_triangles(obj.data) * scale + offset
            obj.data.uv_layers[UV_NAME].uv.foreach_set("vector", uv.astype(np.float32).ravel())
            obj.data.uv_layers.active_index = 0
            obj.data.uv_layers[0].active_render = True
        bindings.append({"Id": item["Id"], "ScaleOffset": indirect.vec4(*scale, *offset), "Model": model})
    return bindings


def reflection_args(job, probe, folder, output):
    images = list(map(Path, job["Images"]))
    if len(images) not in (0, 1, 6) or any(not path.is_absolute() for path in images):
        raise ValueError("Choose a capture point, one panorama or six cubemap faces")
    return argparse.Namespace(
        output=output / "reflections" / f"{probe['Id']}.texture", work_dir=folder,
        position=None if images else vector(probe["Position"]),
        panorama=images[0] if len(images) == 1 else None, cube=images if len(images) == 6 else None,
        height=job["Height"], samples=job["FilterSamples"], render_samples=job["Samples"],
        exposure=job["Exposure"])


def run(job_path, validate_only):
    if not bpy.app.background:
        raise RuntimeError("Run this script in a separate background Blender process")
    folder = job_path.resolve().parent
    job = json.loads(job_path.read_text(encoding="utf-8-sig"))
    snapshot = json.loads((folder / "scene.json").read_text(encoding="utf-8-sig"))
    # The engine's serdepp JSON adapter writes null for an empty std::vector.
    for document, fields in ((job, ("Objects", "Reflections", "Images")),
                             (snapshot, ("Objects", "Reflections", "Lights"))):
        for field in fields:
            if document[field] is None:
                document[field] = []
    name = job["Name"]
    if not re.fullmatch(r"[A-Za-z0-9_-]+", name):
        raise ValueError("Invalid lighting version name")
    root = f"/lighting/{name}"
    output = folder / "output" / "lighting" / name
    result_path = folder / "result.json"
    if not validate_only and (output.exists() or result_path.exists()):
        raise ValueError("Use an empty job directory for each bake")
    stage("Checking settings")
    diffuse = job["Grid"] or job["Lightmaps"]
    if not diffuse and not job["Reflections"]:
        raise ValueError("Select at least one lighting output")
    if job["Lightmaps"] and not job["Objects"]:
        raise ValueError("Select at least one object for lightmaps")
    if not 1 <= job["Samples"] <= 4096:
        raise ValueError("Expected 1..4096 Cycles samples")
    if diffuse:
        if job["Grid"] and any(type(value) is not int for value in vector(job["Count"])):
            raise ValueError("Expected an integer probe count on each axis")
        args = argparse.Namespace(
            name=name, output=output, virtual_root=root, pipeline=folder / "pipeline.json",
            grid=vector(job["Count"]) if job["Grid"] else None,
            origin=vector(job["Origin"]), spacing=vector(job["Spacing"]),
            size=job["Size"] if job["Lightmaps"] else 16, samples=job["Samples"],
            margin=job["Margin"] if job["Lightmaps"] else 0,
            objects=job["Objects"] if job["Lightmaps"] else [], unwrap=job["Lightmaps"] and job["Unwrap"],
            direct=False, environment=any(vector(snapshot["World"])))
        pipeline, uniforms = indirect.validate(args)
    probes = list(selected(snapshot["Reflections"], job["Reflections"], "reflection probe"))
    reflections = [reflection_args(job, probe, folder, output) for probe in probes]
    source = reflection.validate(reflections[0]) if reflections else None

    stage("Building the scene")
    scene = bpy.context.scene
    for obj in list(scene.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    add_lights(scene, snapshot)
    indirect.configure_cycles(job["Samples"])
    items = [(item, build_object(folder, item, job["Lightmaps"], job["Unwrap"]))
             for item in selected(snapshot["Objects"], job["Objects"], "object")]
    result = {"Reflections": [], "Lightmaps": []}
    if job["Lightmaps"]:
        stage("Checking UV2 and packing the atlas")
        result["Lightmaps"] = prepare_lightmaps(args, folder, items, validate_only)
    if validate_only:
        stage("Validation complete")
        return

    for probe, settings in zip(probes, reflections, strict=True):
        stage(f"Reflection probe {probe['Name']} ({probe['Id']})")
        clipped = reflection.bake(settings, source)
        result["Reflections"].append({"Id": probe["Id"], "Atlas": f"{root}/reflections/{probe['Id']}.texture",
                                      "Clipped": clipped})
    if diffuse:
        stage("Baking indirect lighting")
        objects = [obj for _, meshes in items for obj in meshes] if job["Lightmaps"] else []
        indirect.bake_maps(args, pipeline, uniforms, objects, UV_NAME)
    stage("Writing result")
    indirect.write_json(result_path, result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("job", type=Path)
    parser.add_argument("--validate", action="store_true")
    options = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    run(options.job, options.validate)

