"""Executed by Blender in background mode. Exchange only JSON and PNG with the host."""
import json
import math
from pathlib import Path
import sys

import bpy
from mathutils import Euler, Vector

GEOMETRY = {"MESH", "CURVE", "SURFACE", "FONT", "META"}


def open_model(path):
    if path.suffix.lower() == ".blend":
        bpy.ops.wm.open_mainfile(filepath=str(path), load_ui=False, use_scripts=False)
    else:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=str(path))
    return bpy.context.scene


def animated_owners(scene):
    for obj in scene.objects:
        yield obj
        keys = getattr(obj.data, "shape_keys", None)
        if keys:
            yield keys


def inventory(scene):
    return {
        "fps": scene.render.fps / scene.render.fps_base,
        "range": [scene.frame_start, scene.frame_end],
        "objects": [{"name": obj.name, "type": obj.type} for obj in scene.objects],
        "materials": [material.name for material in bpy.data.materials],
        "armatures": [{"name": obj.name, "bones": [
            {"name": bone.name, "parent": bone.parent.name if bone.parent else None}
            for bone in obj.data.bones]} for obj in scene.objects if obj.type == "ARMATURE"],
        "actions": [{"name": action.name, "range": list(action.frame_range)}
                    for action in bpy.data.actions],
        "tracks": sorted({track.name for owner in animated_owners(scene) if owner.animation_data
                          for track in owner.animation_data.nla_tracks}),
    }


def select_action(scene, clip):
    name, target = clip["action"], clip["target"]
    if not name:
        return
    if target:
        obj = scene.objects.get(target)
        action = bpy.data.actions.get(name)
        if obj is None or action is None:
            raise ValueError(f"Missing action {name!r} or target {target!r}. Run inspect.")
        data = obj.animation_data_create()
        data.use_nla = False
        data.action = action
        slots = list(getattr(action, "slots", []))
        if len(slots) == 1:
            data.action_slot = slots[0]
        elif len(slots) > 1 and data.action_slot is None:
            raise ValueError(f"Ambiguous action slot for {target!r}. Use a named NLA track.")
        return

    # glTF imports can split one clip across several animated objects and shape keys.
    found = False
    for owner in animated_owners(scene):
        data = owner.animation_data
        if not data or not data.nla_tracks:
            continue
        data.action = None
        data.use_nla = True
        for track in data.nla_tracks:
            track.is_solo = False
            track.mute = track.name != name
            found |= track.name == name
    if not found:
        raise ValueError(f"No NLA track {name!r}. For a Blender action also specify target.")


def bounds():
    graph = bpy.context.evaluated_depsgraph_get()
    for instance in graph.object_instances:
        obj = instance.object
        if obj.hide_render or obj.type not in GEOMETRY:
            continue
        for corner in obj.bound_box:
            yield instance.matrix_world @ Vector(corner)


def animated_bounds(source, settings):
    for clip in settings["clips"]:
        scene = open_model(source)
        select_action(scene, clip)
        for frame in range(clip["start"], clip["end"], clip["step"]):
            scene.frame_set(frame)
            yield from bounds()


def frame_scene(points, settings, rotations):
    # A common scale across every pose and view prevents jitter and clipping.
    low = Vector((math.inf,) * 3)
    high = Vector((-math.inf,) * 3)
    # Keep only projected extrema, even for long clips with many mesh instances.
    axes = [axis for rotation in rotations for axis in list(rotation.to_matrix().transposed())[:2]]
    minima = [math.inf] * len(axes)
    maxima = [-math.inf] * len(axes)
    found = False
    for point in points:
        found = True
        for i in range(3):
            low[i] = min(low[i], point[i])
            high[i] = max(high[i], point[i])
        for i, axis in enumerate(axes):
            value = axis.dot(point)
            minima[i] = min(minima[i], value)
            maxima[i] = max(maxima[i], value)
    if not found:
        raise ValueError("No renderable geometry")
    center = (low + high) / 2
    width, height = settings["resolution"]
    extent = 0.0
    for i, axis in enumerate(axes):
        middle = axis.dot(center)
        half_span = max(maxima[i] - middle, middle - minima[i])
        extent = max(extent, half_span if i % 2 == 0 else half_span * width / height)
    if not math.isfinite(extent) or extent <= 0:
        raise ValueError("Empty or degenerate projection")
    scale = 2 * extent / (1 - 2 * settings["margin"])
    pivot = center.copy()
    if settings["pivot"] == "bottom_center":
        pivot.z = low.z
    elif settings["pivot"] == "origin":
        pivot = Vector((0, 0, 0))
    return center, pivot, scale, (high - low).length


def add_object(scene, data):
    obj = bpy.data.objects.new(data.name, data)
    scene.collection.objects.link(obj)
    return obj


def studio(scene, camera):
    for obj in scene.objects:
        if obj.type == "LIGHT":
            obj.hide_render = True
    scene.world = bpy.data.worlds.new("Baker fill")
    scene.world.color = (0.45, 0.45, 0.45)
    for name, direction, energy in [
        ("Key", (-4, 5, 4), 2.4), ("Fill", (4, 1, 2), 0.8), ("Rim", (2, 3, -4), 2.0)
    ]:
        light = add_object(scene, bpy.data.lights.new(name, "SUN"))
        light.parent = camera
        light.rotation_euler = Vector(direction).to_track_quat("Z", "Y").to_euler()
        light.data.energy = energy
        light.data.angle = math.radians(12)


def setup_camera(scene, settings, scale, radius):
    render = scene.render
    render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = settings["samples"]
    scene.cycles.use_denoising = True
    render.resolution_x, render.resolution_y = settings["resolution"]
    render.resolution_percentage = 100
    render.pixel_aspect_x = render.pixel_aspect_y = 1
    render.use_border = False
    render.use_compositing = False
    render.use_sequencer = False
    render.use_motion_blur = False
    render.film_transparent = True
    render.image_settings.file_format = "PNG"
    render.image_settings.color_mode = "RGBA"
    render.image_settings.color_depth = "8"
    render.use_file_extension = True
    camera = add_object(scene, bpy.data.cameras.new("Baker camera"))
    scene.camera = camera
    camera.data.type = "ORTHO"
    camera.data.sensor_fit = "HORIZONTAL"
    camera.data.ortho_scale = scale
    camera.data.clip_start = max(radius * 0.001, 0.000001)
    camera.data.clip_end = radius * 10
    if settings["lighting"] == "studio":
        studio(scene, camera)
    return camera


def copy_input(tree, source, destination):
    if source.is_linked:
        tree.links.new(source.links[0].from_socket, destination)
    else:
        destination.default_value = source.default_value


def orm_color(tree, shader, overrides, distance):
    ao = tree.nodes.new("ShaderNodeAmbientOcclusion")
    ao.inputs["Distance"].default_value = distance
    ao.samples = 8
    combined = tree.nodes.new("ShaderNodeCombineColor")
    combined.mode = "RGB"
    tree.links.new(ao.outputs["AO"], combined.inputs[0])
    for index, (name, default) in enumerate((("Roughness", 0.5), ("Metallic", 0.0)), 1):
        target = combined.inputs[index]
        if name.lower() in overrides:
            target.default_value = overrides[name.lower()]
        elif shader.type == "BSDF_PRINCIPLED":
            copy_input(tree, shader.inputs[name], target)
        else:
            target.default_value = default
    return combined.outputs[0]


def surface_material(material, channel, overrides, distance):
    # Each pass opens a fresh copy of the source. Keep texture graphs, UVs,
    # alpha and linked normal/bump inputs, replacing only the surface output.
    if not material.use_nodes:
        material.use_nodes = True
        material.node_tree.nodes.get("Principled BSDF").inputs["Base Color"].default_value = material.diffuse_color
    tree = material.node_tree
    output = tree.get_output_node("CYCLES")
    if not output or not output.inputs["Surface"].is_linked:
        raise ValueError(f"{material.name}: missing Cycles surface")
    shader = output.inputs["Surface"].links[0].from_node
    if shader.type not in ("BSDF_PRINCIPLED", "BSDF_DIFFUSE", "EMISSION"):
        raise ValueError(f"{material.name}: surfaceMaps needs a direct Principled, Diffuse or Emission surface, got {shader.type}")
    emission = tree.nodes.new("ShaderNodeEmission")
    if channel == "albedo":
        color = "Base Color" if shader.type == "BSDF_PRINCIPLED" else "Color"
        copy_input(tree, shader.inputs[color], emission.inputs["Color"])
    elif channel == "depth":
        tree.links.new(tree.nodes.new("ShaderNodeCameraData").outputs["View Z Depth"], emission.inputs["Color"])
    elif channel == "orm":
        tree.links.new(orm_color(tree, shader, overrides, distance), emission.inputs["Color"])
    else:
        normal = shader.inputs.get("Normal")
        vector = (normal.links[0].from_socket if normal and normal.is_linked
                  else tree.nodes.new("ShaderNodeNewGeometry").outputs["Normal"])
        encode = tree.nodes.new("ShaderNodeVectorMath")
        encode.operation = "MULTIPLY_ADD"
        tree.links.new(vector, encode.inputs[0])
        encode.inputs[1].default_value = (0.5, 0.5, 0.5)
        encode.inputs[2].default_value = (0.5, 0.5, 0.5)
        tree.links.new(encode.outputs[0], emission.inputs["Color"])
    surface = emission.outputs[0]
    alpha = shader.inputs.get("Alpha")
    if alpha and (alpha.is_linked or alpha.default_value < 1):
        mix = tree.nodes.new("ShaderNodeMixShader")
        copy_input(tree, alpha, mix.inputs[0])
        tree.links.new(tree.nodes.new("ShaderNodeBsdfTransparent").outputs[0], mix.inputs[1])
        tree.links.new(surface, mix.inputs[2])
        surface = mix.outputs[0]
    tree.links.new(surface, output.inputs["Surface"])


def setup_surface_pass(scene, channel, settings, radius):
    scene.view_settings.view_transform = "Standard" if channel == "albedo" else "Raw"
    scene.display_settings.display_device = "sRGB"
    scene.view_settings.look = "None"
    scene.view_settings.exposure = 0
    scene.view_settings.gamma = 1
    scene.view_settings.use_curve_mapping = False
    scene.render.dither_intensity = 0
    scene.cycles.use_denoising = False
    scene.cycles.max_bounces = 0
    fallback = bpy.data.materials.new("Baker default")
    fallback.use_nodes = True
    materials = set()
    for obj in scene.objects:
        if obj.hide_render or obj.type not in GEOMETRY:
            continue
        if not obj.material_slots:
            obj.data.materials.append(fallback)
        for slot in obj.material_slots:
            if not slot.material:
                slot.material = fallback
            materials.add(slot.material)
    overrides = settings.get("materials", {})
    missing = overrides.keys() - {material.name for material in materials}
    if missing:
        raise ValueError(f"Unknown render.materials names: {sorted(missing)}")
    distance = settings.get("aoDistance", radius * 0.15)
    for material in materials:
        surface_material(material, channel, overrides.get(material.name, {}), distance)


def layer_objects(scene, layers):
    objects = {obj.name: obj for obj in scene.objects if obj.type in GEOMETRY and not obj.hide_render}
    requested = {name for layer in layers for name in layer["objects"]}
    if missing := requested - objects.keys():
        raise ValueError(f"Unknown or non-renderable layer objects: {sorted(missing)}. Run inspect.")
    if extra := objects.keys() - requested:
        raise ValueError(f"Assign remaining geometry to layers: {sorted(extra)}")
    return [[objects[name] for name in layer["objects"]] for layer in layers]


def setup_layer(scene, layers, index):
    # Spine draws slots back to front. Earlier geometry cuts out the current
    # layer wherever it is physically closer. Later slots paint over this one.
    # Leave non-camera rays enabled so all layers share shadows and reflections.
    for order, objects in enumerate(layer_objects(scene, layers)):
        for obj in objects:
            if order < index:
                obj.is_holdout = True
            elif order > index:
                obj.visible_camera = False


def render_clip(source, settings, clip, rotations, center, scale, radius, directory, channel, layer=None):
    scene = open_model(source)
    select_action(scene, clip)
    camera = setup_camera(scene, settings, scale, radius)
    if layer is not None:
        setup_layer(scene, settings["layers"], layer)
    elif channel:
        setup_surface_pass(scene, channel, settings, radius)
    elif settings.get("layers"):
        layer_objects(scene, settings["layers"])
    fps = scene.render.fps / scene.render.fps_base
    for view_index, rotation in enumerate(rotations):
        camera.rotation_euler = rotation
        camera.location = center + rotation.to_matrix() @ Vector((0, 0, radius * 2))
        for index, frame in enumerate(range(clip["start"], clip["end"], clip["step"])):
            scene.frame_set(frame)
            scene.camera = camera
            key = f"{clip['name']}_v{view_index:03d}_f{index:04d}"
            filename = key + (f".{channel}" if channel else "") + ".png"
            scene.render.filepath = str(directory / filename)
            if "FINISHED" not in bpy.ops.render.render(write_still=True):
                raise RuntimeError(f"Rendering failed for {filename}")
            duration = min(clip["step"], clip["end"] - frame) / fps
            yield dict(name=key, clip=clip["name"], view=view_index,
                       frame=frame, duration=duration, image=filename)


def rest_hierarchy(armature, settings, layers):
    # Include the ancestors of every rigid part, omitting unused IK controls.
    bones = armature.data.bones
    parents = settings["parents"]
    ordered = {}
    visiting = set()

    def visit(name):
        if name in ordered:
            return
        if name in visiting:
            raise ValueError(f"Cycle in exported bone hierarchy at {name!r}")
        bone = bones.get(name)
        if bone is None:
            raise ValueError(f"Unknown bone {name!r} on {armature.name!r}. Run inspect.")
        visiting.add(name)
        parent = parents.get(name, bone.parent.name if bone.parent else None)
        if parent is not None:
            visit(parent)
        matrix = armature.matrix_world
        if "action" in settings:
            posed = armature.pose.bones[name]
            ordered[name] = (parent, matrix @ posed.head, matrix @ posed.tail)
        else:
            ordered[name] = (parent, matrix @ bone.head_local, matrix @ bone.tail_local)
        visiting.remove(name)

    for layer in layers:
        visit(layer["bone"])
    if unused := parents.keys() - ordered.keys():
        raise ValueError(f"Unused parent overrides: {sorted(unused)}")
    return ordered


def capture_rig(scene, settings, directory, views, rotations, center, pivot, scale, radius):
    rig = settings["rig"]
    layers = settings["layers"]
    groups = layer_objects(scene, layers)
    graph = bpy.context.evaluated_depsgraph_get()
    armature = scene.objects[rig["armature"]].evaluated_get(graph)
    hierarchy = rest_hierarchy(armature, rig, layers)
    centers = {}
    extents = {}
    for layer, objects in zip(layers, groups, strict=True):
        corners = []
        for obj in objects:
            evaluated = obj.evaluated_get(graph)
            corners.extend(evaluated.matrix_world @ Vector(corner) for corner in evaluated.bound_box)
        centers[layer["name"]] = (Vector(layer["depthPoint"]) if "depthPoint" in layer
                                  else sum(corners, Vector()) / len(corners))
        head = hierarchy[layer["bone"]][1]
        extents[layer["name"]] = [limit(p[i] for p in corners) - head[i]
                                  for limit in (min, max) for i in range(3)]

    # Identical silhouettes require the same scale and pivot. Bounds catch
    # misplaced copies cheaply; matching materials remain the author's choice.
    for layer in layers:
        if "reuse" in layer:
            original = extents[layer["reuse"]]
            copy = extents[layer["name"]]
            if any(abs(a - b) > scale * 1e-5 for a, b in zip(original, copy)):
                raise ValueError(f"Layer {layer['name']} must match {layer['reuse']} relative to its bone head")

    pixels = settings["resolution"][0] / scale
    for index, (view, rotation) in enumerate(zip(views, rotations, strict=True)):
        inverse = rotation.to_matrix().transposed()

        def project(point):
            local = inverse @ (point - pivot)
            return [local.x * pixels, local.y * pixels]

        def depth(point):
            return (inverse @ (point - pivot)).z * pixels

        view["bones"] = [dict(name=name, parent=parent, head=project(head), tail=project(tail), depth=depth(head))
                         for name, (parent, head, tail) in hierarchy.items()]
        # Camera looks along local -Z. Ties retain the recipe order.
        view["depth"] = {name: depth(point) for name, point in centers.items()}
        view["order"] = sorted(centers, key=view["depth"].get)
        view["pose"] = f"pose_v{index:03d}"
        view["skin"] = view["pose"] if index else "default"

    camera = setup_camera(scene, settings, scale, radius)
    frames = []
    for layer, group in zip(layers, groups, strict=True):
        if "reuse" in layer:
            continue
        # Render complete parts, including surfaces hidden in the assembled pose.
        for objects in groups:
            for obj in objects:
                obj.hide_render = objects is not group
        for index, rotation in enumerate(rotations):
            camera.rotation_euler = rotation
            camera.location = center + rotation.to_matrix() @ Vector((0, 0, radius * 2))
            key = f"{layer['name']}_v{index:03d}"
            filename = key + ".png"
            scene.render.filepath = str(directory / filename)
            if "FINISHED" not in bpy.ops.render.render(write_still=True):
                raise RuntimeError(f"Rendering failed for {filename}")
            frames.append(dict(name=key, slot=layer["name"], bone=layer["bone"], view=index, image=filename))
    return dict(version=1, capture=settings, views=views, frames=frames, worldWidth=scale)


def capture(settings, directory):
    source = Path(settings["source"])
    views = []
    rotations = []
    for elevation_index, elevation in enumerate(settings["elevations"]):
        for direction in range(settings["directions"]):
            yaw = (settings["yaw"] + direction * 360 / settings["directions"]) % 360
            views.append(dict(yaw=yaw, elevation=elevation, ring=elevation_index, direction=direction))
            rotations.append(Euler((math.radians(90 - elevation), 0, math.radians(yaw))))
    if settings["mode"] == "directional_rig":
        scene = open_model(source)
        rig = settings["rig"]
        armature = scene.objects.get(rig["armature"])
        if armature is None or armature.type != "ARMATURE":
            raise ValueError(f"Unknown armature {rig['armature']!r}. Run inspect.")
        if "action" in rig:
            armature.data.pose_position = "POSE"
            select_action(scene, dict(action=rig["action"], target=rig["armature"]))
        else:
            armature.data.pose_position = "REST"
        scene.frame_set(rig["frame"])
        for layer in settings["layers"]:
            if "alternateOf" in layer:
                for name in layer["objects"]:
                    scene.objects[name].hide_set(False)
        points = bounds()
    else:
        points = animated_bounds(source, settings)
    center, pivot, scale, radius = frame_scene(points, settings, rotations)
    width, height = settings["resolution"]
    for view, rotation in zip(views, rotations):
        projected = rotation.to_matrix().transposed() @ (pivot - center)
        view["pivot"] = [width / 2 + projected.x * width / scale, height / 2 - projected.y * width / scale]

    if settings["mode"] == "directional_rig":
        return capture_rig(scene, settings, directory, views, rotations, center, pivot, scale, radius)

    frames = []
    for clip in settings["clips"]:
        args = source, settings, clip, rotations, center, scale, radius, directory
        samples = list(render_clip(*args, None))
        if settings.get("surfaceMaps"):
            channels = ("albedo", "normal", "orm") if settings.get("orm") else ("albedo", "normal")
            for channel in channels:
                for sample, layer in zip(samples, render_clip(*args, channel), strict=True):
                    sample[channel] = layer["image"]
        for index, layer in enumerate(settings.get("layers", [])):
            name = layer["name"]
            images = render_clip(*args, "layer-" + name, layer=index)
            for sample, image in zip(samples, images, strict=True):
                sample.setdefault("layers", {})[name] = image["image"]
        if settings.get("selfShadow"):
            sys.path.insert(0, str(Path(__file__).parent))
            from self_shadow import bake_visibility
            scene = open_model(source)
            select_action(scene, clip)
            scene.frame_set(clip["start"])
            camera = setup_camera(scene, settings, scale, radius)
            setup_surface_pass(scene, "depth", settings, radius)
            bake_visibility(scene, camera, samples, rotations, center, scale, radius, directory)
        frames.extend(samples)
    return dict(version=1, capture=settings, views=views, frames=frames, worldWidth=scale)


def main():
    command, request, output = sys.argv[sys.argv.index("--") + 1:]
    output = Path(output)
    if command == "inspect":
        result = inventory(open_model(Path(request)))
    else:
        result = capture(json.loads(Path(request).read_text(encoding="utf-8")), output.parent)
    output.write_text(json.dumps(result, indent=2, allow_nan=False), encoding="utf-8")


if __name__ == "__main__":
    main()
