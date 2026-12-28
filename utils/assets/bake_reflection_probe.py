"""Bake a local RGBM reflection atlas from a panorama, cubemap or Blender point."""

import argparse
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

import numpy as np


# Match faceDirection() in environmentPrefilter.frag.glsl, first row at v=0.
FORWARD = np.array([(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)], np.float32)
DOWN = np.array([(0, -1, 0)] * 2 + [(0, 0, 1), (0, 0, -1)] + [(0, -1, 0)] * 2, np.float32)
RIGHT = np.cross(FORWARD, DOWN)
LEVELS = 6
RGBM_RANGE = 16.0


def blender_image(path):
    import bpy

    image = bpy.data.images.load(str(path.resolve()), check_existing=False)
    try:
        width, height = image.size
        pixels = np.empty(height * width * 4, np.float32)
        image.pixels.foreach_get(pixels)
        return pixels.reshape(height, width, 4)[::-1, :, :3].copy()
    finally:
        bpy.data.images.remove(image)


def read_image(path):
    if path.suffix.lower() == ".npy":
        rgb = np.load(path, allow_pickle=False)
        if rgb.dtype.kind != "f":
            raise ValueError("Expected floating-point linear RGB in .npy")
        return rgb.astype(np.float32, copy=False)
    if "bpy" in sys.modules:
        return blender_image(path)
    if path.suffix.lower() not in (".png", ".jpg", ".jpeg"):
        raise ValueError("Use sRGB PNG/JPEG, linear .npy or launch through Blender for HDR/EXR")
    from PIL import Image

    with Image.open(path) as image:
        srgb = np.asarray(image.convert("RGB"), dtype=np.float32) / 255.0
    return np.where(srgb <= 0.04045, srgb / 12.92, ((srgb + 0.055) / 1.055) ** 2.4)


def capture_cube(position, size, samples, work_dir=None):
    if "bpy" not in sys.modules:
        raise ValueError("--position requires running the script inside background Blender")
    import bpy
    from mathutils import Matrix, Vector

    if not bpy.app.background:
        raise ValueError("Use a background Blender session to leave the interactive scene untouched")

    def blender_vector(xyz):
        x, y, z = xyz
        return Vector((x, -z, y))

    scene = bpy.context.scene
    camera = bpy.data.cameras.new("Probe capture")
    camera.angle = np.pi / 2
    camera.clip_start = 0.01
    camera.clip_end = 10000
    scene.camera = bpy.data.objects.new("Probe capture", camera)
    scene.collection.objects.link(scene.camera)
    render = scene.render
    render.engine = "CYCLES"
    scene.cycles.samples = samples
    render.resolution_x = render.resolution_y = size
    render.resolution_percentage = 100
    render.pixel_aspect_x = render.pixel_aspect_y = 1
    render.use_border = render.use_compositing = render.use_sequencer = False
    render.film_transparent = False
    render.image_settings.file_format = "OPEN_EXR"
    render.image_settings.color_mode = "RGB"
    render.image_settings.color_depth = "32"
    faces = []
    with TemporaryDirectory(prefix="ikigai-reflection-", dir=work_dir) as folder:
        path = Path(folder) / "face.exr"
        for forward, right, down in zip(FORWARD, RIGHT, DOWN):
            # A camera looks down local -Z. Its horizontal axis is opposite to
            # the cubemap convention, so mirror the finished frame.
            basis = Matrix([blender_vector(-axis) for axis in (right, down, forward)])
            transform = basis.transposed().to_4x4()
            transform.translation = blender_vector(position)
            scene.camera.matrix_world = transform
            if "FINISHED" not in bpy.ops.render.render():
                raise RuntimeError("Probe render failed")
            # save_render takes a literal filename. render.filepath is a template
            # where '#' and braces in temporary directory names have special meaning.
            bpy.data.images["Render Result"].save_render(str(path), scene=scene)
            faces.append(blender_image(path)[:, ::-1])
    return np.stack(faces)


def sample(source, rays):
    height, width = source.shape[-3:-1]
    if source.ndim == 3:
        u = 0.5 + np.arctan2(rays[..., 2], rays[..., 0]) / (2 * np.pi)
        v = np.arccos(np.clip(rays[..., 1], -1, 1)) / np.pi
        x = u * width - 0.5
        index = ()
    else:
        axis = np.argmax(np.abs(rays), axis=-1)
        major = np.take_along_axis(rays, axis[..., None], axis=-1)[..., 0]
        face = axis * 2 + (major < 0)
        uv_scale = 0.5 / np.abs(major)
        u = 0.5 + uv_scale * np.sum(rays * RIGHT[face], axis=-1)
        v = 0.5 + uv_scale * np.sum(rays * DOWN[face], axis=-1)
        x = np.clip(u * width - 0.5, 0, width - 1)
        index = (face,)
    y = np.clip(v * height - 0.5, 0, height - 1)
    x0 = np.floor(x).astype(np.int32)
    y0 = np.floor(y).astype(np.int32)
    x1 = (x0 + 1) % width
    y1 = np.minimum(y0 + 1, height - 1)
    fx = (x - x0).astype(np.float32)[..., None]
    fy = (y - y0).astype(np.float32)[..., None]

    def row(i):
        return source[index + (i, x0)] * (1 - fx) + source[index + (i, x1)] * fx

    return row(y0) * (1 - fy) + row(y1) * fy


def ggx_kernel(roughness, count):
    # For split-sum IBL the view equals the normal. Reflect V around a GGX
    # half vector, reject samples below the horizon and normalize N.L weights.
    i = np.arange(count, dtype=np.float64)
    xi = (i + 0.5) / count
    cos_h_sq = (1 - xi) / (1 - xi + roughness ** 4 * xi)
    z = 2 * cos_h_sq - 1
    phi = i[z > 0] * (np.pi * (3 - np.sqrt(5)))
    z = z[z > 0]
    r = np.sqrt(1 - z * z)
    return np.array([r * np.cos(phi), r * np.sin(phi), z, z / z.sum()], np.float32)[..., None]


def prefilter(source, height, samples):
    row, col = np.indices((height, 2 * height), dtype=np.float32).reshape(2, -1)
    latitude = np.pi * (0.5 - (row + 0.5) / height)
    longitude = np.pi * ((col + 0.5) / height - 1)
    c, s = np.cos(longitude), np.sin(longitude)
    normal = np.stack((np.cos(latitude) * c, np.sin(latitude), np.cos(latitude) * s), axis=-1)
    tangent = np.stack((-s, np.zeros_like(s), c), axis=-1)
    bitangent = np.cross(normal, tangent)
    result = np.empty((LEVELS, len(row), 3), np.float32)
    result[0] = sample(source, normal)
    for level in range(1, LEVELS):
        x, y, z, weight = ggx_kernel(level / (LEVELS - 1), samples)
        # Bound the number of temporaries independently of atlas and kernel size.
        batch = 65536 // samples
        for start in range(0, len(row), batch):
            block = slice(start, start + batch)
            rays = tangent[block, None] * x + bitangent[block, None] * y + normal[block, None] * z
            result[level, block] = (sample(source, rays) * weight).sum(axis=1)
    return result.reshape(LEVELS * height, 2 * height, 3)


def encode(rgb):
    rgb = np.clip(rgb / RGBM_RANGE, 0, 1)
    multiplier = np.maximum(1, np.ceil(rgb.max(axis=-1, keepdims=True) * 255))
    color = np.rint(rgb * (255 * 255) / multiplier)
    rgba = np.concatenate((color, multiplier), axis=-1).astype(np.uint8)
    return np.pad(rgba, ((0, 0), (1, 1), (0, 0)), mode="wrap")


def validate(args):
    if args.output.suffix != ".texture":
        raise ValueError("Expected a .texture output")
    if not 2 <= args.height <= 256 or not 8 <= args.samples <= 4096 or not 1 <= args.render_samples <= 4096:
        raise ValueError("Expected height 2..256, samples 8..4096 and render samples 1..4096")
    if not -32 <= args.exposure <= 32:
        raise ValueError("Exposure must be within -32..32 EV")
    if args.position is not None:
        if not np.isfinite(args.position).all():
            raise ValueError("Expected a finite engine-space position")
        return None
    elif args.cube:
        source = np.stack([read_image(face) for face in args.cube])
    else:
        source = read_image(args.panorama)
    cube = args.panorama is None
    if source.ndim != (4 if cube else 3) or source.shape[-1] != 3 or source.shape[-3] < 1:
        raise ValueError("Expected RGB images")
    if source.shape[-2] != source.shape[-3] * (1 if cube else 2):
        raise ValueError("Expected a 2:1 panorama or six equal square faces")
    if not np.isfinite(source).all():
        raise ValueError("Non-finite source radiance")
    return source


def bake(args, source=None):
    if source is None:
        source = validate(args)
    if source is None:
        source = capture_cube(args.position, max(32, args.height), args.render_samples, getattr(args, "work_dir", None))
    rgb = prefilter(np.maximum(source, 0), args.height, args.samples) * (2.0 ** args.exposure)
    if not np.isfinite(rgb).all():
        raise ValueError("Radiance overflow")
    atlas = encode(rgb)
    resource = {
        "TexType": "TEXTURE_2D", "PixelType": "RGBA_INT", "Channels": 4,
        "Width": atlas.shape[1], "Height": atlas.shape[0], "UseMipmap": False,
        "MinFilter": "LINEAR", "MagFilter": "LINEAR", "WrapS": "CLAMP_TO_EDGE", "WrapT": "CLAMP_TO_EDGE",
        "ColorData": atlas.ravel().tolist(),
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(resource, separators=(",", ":")), encoding="utf-8")
    clipped = np.count_nonzero(rgb.max(axis=-1) > RGBM_RANGE)
    print(f"{args.output}: {atlas.shape[1]}x{atlas.shape[0]} RGBA8, {clipped} texels above RGBM range", flush=True)
    return int(clipped)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--panorama", type=Path, help="2:1 lat-long RGB, +X at center, +Y at top")
    mode.add_argument("--cube", type=Path, nargs=6, metavar=("PX", "NX", "PY", "NY", "PZ", "NZ"))
    mode.add_argument("--position", type=float, nargs=3, metavar=("X", "Y", "Z"), help="Blender capture at engine coordinates")
    parser.add_argument("--height", type=int, default=64, help="Height of one panorama")
    parser.add_argument("--samples", type=int, default=128, help="GGX samples per texel")
    parser.add_argument("--render-samples", type=int, default=32, help="Cycles samples per pixel")
    parser.add_argument("--exposure", type=float, default=0, help="Exposure adjustment in stops")
    argv = sys.argv[sys.argv.index("--") + 1:] if "bpy" in sys.modules and "--" in sys.argv else None
    try:
        bake(parser.parse_args(argv))
    except (OSError, ValueError, RuntimeError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
