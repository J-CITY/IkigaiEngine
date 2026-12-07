"""Four directional visibility channels, reprojected from orthographic depth captures."""
import math
from pathlib import Path
import struct
import tempfile
import zlib

import bpy
import numpy as np
from mathutils import Euler, Vector


def capture_depth(scene, camera, rotation, center, radius, path):
    camera.rotation_euler = rotation
    camera.location = center + rotation.to_matrix() @ Vector((0, 0, radius * 2))
    scene.render.filepath = str(path)
    if "FINISHED" not in bpy.ops.render.render(write_still=True):
        raise RuntimeError("Failed to render impostor visibility depth")
    image = bpy.data.images.load(str(path), check_existing=False)
    try:
        width, height = image.size
        pixels = np.empty(width * height * 4, dtype=np.float32)
        image.pixels.foreach_get(pixels)
        rgba = pixels.reshape(height, width, 4)
        # Blender exposes EXR rows bottom-up and RGB premultiplied by coverage.
        return np.divide(rgba[:, :, 0], rgba[:, :, 3], out=np.zeros((height, width), np.float32),
                         where=rgba[:, :, 3] > 0.01)
    finally:
        bpy.data.images.remove(image)


def write_visibility(path, values):
    # PNG alpha is the fourth light direction. Bypass color management and premultiplication.
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    height, width = values.shape[:2]
    rows = b"".join(b"\0" + row.tobytes() for row in values[::-1])
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", width, height, 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def bake_visibility(scene, camera, samples, rotations, center, scale, radius, directory):
    scene.render.image_settings.file_format = "OPEN_EXR"
    scene.render.image_settings.color_depth = "32"
    scene.cycles.samples = 1
    width, height = scene.render.resolution_x, scene.render.resolution_y
    yy, xx = np.indices((height, width), dtype=np.float32)
    pitch = scale / width
    x = (xx + 0.5 - width / 2) * pitch
    y = (yy + 0.5 - height / 2) * pitch
    with tempfile.TemporaryDirectory(dir=directory) as temporary:
        path = Path(temporary) / "depth.exr"
        # Square light frusta encompass the bounding sphere at every azimuth.
        light_width = max(width, height)
        scene.render.resolution_x = scene.render.resolution_y = light_width
        camera.data.ortho_scale = 2 * radius
        light_pitch = camera.data.ortho_scale / light_width
        lights = []
        # Blender +X, -Y, -X, +Y correspond to engine +X, +Z, -X, -Z.
        for yaw in (90, 0, 270, 180):
            rotation = Euler((math.radians(45), 0, math.radians(yaw)))
            lights.append((np.asarray(rotation.to_matrix()), capture_depth(scene, camera, rotation, center, radius, path)))
        camera.data.ortho_scale = scale
        scene.render.resolution_x, scene.render.resolution_y = width, height
        for sample in samples:
            rotation = rotations[sample["view"]]
            depth = capture_depth(scene, camera, rotation, center, radius, path)
            points = np.stack((x, y, 2 * radius - depth), axis=-1) @ np.asarray(rotation.to_matrix()).T
            channels = []
            for basis, shadow in lights:
                local = points @ basis
                uv = local[:, :, :2] / light_pitch + (light_width - 1) / 2
                ix, iy = np.moveaxis(np.floor(uv).astype(int), -1, 0)
                fx, fy = np.moveaxis(uv - np.floor(uv), -1, 0)
                visible = np.zeros_like(depth)
                for dx, wx in ((0, 1 - fx), (1, fx)):
                    for dy, wy in ((0, 1 - fy), (1, fy)):
                        front = shadow[(iy + dy).clip(0, light_width - 1), (ix + dx).clip(0, light_width - 1)]
                        visible += wx * wy * ((front == 0) | (2 * radius - local[:, :, 2] <= front + light_pitch))
                channels.append(np.where(depth > 0, visible, 1))
            sample["selfShadow"] = sample["name"] + ".visibility.png"
            write_visibility(directory / sample["selfShadow"], np.rint(np.stack(channels, -1).clip(0, 1) * 255).astype(np.uint8))
