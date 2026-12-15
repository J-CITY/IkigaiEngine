"""Bake static meshes into the RGBA8 atlas consumed by spSdfMarch.glsl."""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import struct

import numpy as np


ROOT = Path(__file__).resolve().parents[2]
MAX_BYTES = 2 * 1024 * 1024
MAX_DISTANCE = 8.0  # Signed Q3.12 in voxel units.


@dataclass
class Instance:
    name: str
    model: str
    world: np.ndarray
    triangles: np.ndarray
    material: tuple[float, ...]


def resolve(path: str, mounts: list[Path]) -> Path:
    relative = Path(path.replace("\\", "/").lstrip("/"))
    if ".." in relative.parts or relative.drive:
        raise ValueError(f"Invalid asset path {path}")
    matches = {root.resolve() / relative for root in mounts if (root / relative).is_file()}
    if len(matches) != 1:
        raise ValueError(f"Expected one match for {path}, found {len(matches)}. Check --mount.")
    return matches.pop()


def read_obj(path: Path) -> np.ndarray:
    vertices, triangles = [], []
    with path.open(encoding="utf-8-sig") as source:
        for number, line in enumerate(source, 1):
            items = line.partition("#")[0].split()
            if not items or items[0] not in ("v", "f"):
                continue
            if len(items) < 4:
                raise ValueError(f"{path}:{number}: incomplete vertex or face")
            if items[0] == "v":
                vertices.append(tuple(map(float, items[1:4])))
                continue
            indices = []
            for token in items[1:]:
                index = int(token.split("/")[0])
                if not index or abs(index) > len(vertices):
                    raise ValueError(f"{path}:{number}: invalid OBJ index")
                indices.append(index - 1 if index > 0 else len(vertices) + index)
            for i in range(2, len(indices)):
                triangles.append((indices[0], indices[i - 1], indices[i]))
    if not triangles:
        raise ValueError(f"{path}: empty mesh")
    return np.asarray(vertices)[triangles]


def vector(value: dict, default: float = 0.0) -> tuple[float, ...]:
    return tuple(float(value.get(axis, default)) for axis in "XYZ")


def local_matrix(transform: dict) -> np.ndarray:
    # TransformComponent uses T * Rz * Ry * Rx * S with angles in degrees.
    angles = np.radians(vector(transform.get("LocalRotation", {})))
    cx, cy, cz = np.cos(angles)
    sx, sy, sz = np.sin(angles)
    rotation = np.array([
        [cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz],
        [cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz],
        [-sy, sx * cy, cx * cy],
    ])
    matrix = np.eye(4)
    matrix[:3, :3] = rotation * vector(transform.get("LocalScale", {}), 1)
    matrix[:3, 3] = vector(transform.get("LocalPosition", {}))
    return matrix


def component(obj: dict, key: str) -> dict:
    return next((item for item in obj["Components"] if key in item), {})


def scene_instances(path: Path, names: set[str], mounts: list[Path], fallback: tuple) -> list[Instance]:
    objects = json.loads(path.read_text(encoding="utf-8-sig"))["Objects"]
    by_id = {obj["Id"]: obj for obj in objects}
    if len(by_id) != len(objects):
        raise ValueError("Duplicate object IDs")
    meshes = {}
    instances = []
    for obj in objects:
        name = obj["Name"]
        model = component(obj, "ModelRendererType").get("Path")
        if not model or (names and name not in names):
            continue
        world = np.eye(4)
        node = obj
        ancestors = set()
        while node is not None:
            if node["Id"] in ancestors:
                raise ValueError(f"{name}: cyclic hierarchy")
            ancestors.add(node["Id"])
            world = local_matrix(component(node, "TransformComponentType")) @ world
            parent = node.get("ParentId", -1)
            node = by_id[parent] if parent != -1 else None
        if not obj.get("IsVisible", True) or any(not by_id[i].get("IsActive", True) for i in ancestors):
            continue
        if model not in meshes:
            meshes[model] = read_mesh(resolve(model, mounts))
        material = fallback
        materials = component(obj, "MaterialRendererType").get("Materials", [])
        if materials and materials[0]:
            source = resolve(materials[0], mounts)
            uniforms = json.loads(source.read_text(encoding="utf-8-sig")).get("Uniforms", {})
            if "data_UBOu_Albedo" in uniforms:
                material = vector(uniforms["data_UBOu_Albedo"]) + fallback[3:]
        triangles = meshes[model] @ world[:3, :3].T + world[:3, 3]
        instances.append(Instance(name, model, world, triangles, material))
    for name in names:
        if sum(i.name == name for i in instances) != 1 or sum(o["Name"] == name for o in objects) != 1:
            raise ValueError(f"{name}: expected one active, visible mesh")
    return instances


def read_mesh(path: Path) -> np.ndarray:
    if path.suffix.lower() == ".obj":
        return read_obj(path)
    raise ValueError(f"{path}: expected static OBJ mesh. Use --object to limit scene selection.")


def check_mesh(instance: Instance, shell: float) -> None:
    triangles = instance.triangles
    if not np.isfinite(triangles).all():
        raise ValueError(f"{instance.name}: non-finite coordinates")
    normals = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
    if np.any(np.linalg.norm(normals, axis=1) == 0):
        raise ValueError(f"{instance.name}: degenerate triangle or zero scale")
    if not shell:
        # Weld coincident positions along UV seams before checking edge incidence.
        indices = np.unique(triangles.reshape(-1, 3), axis=0, return_inverse=True)[1].reshape(-1, 3)
        edges = np.stack((indices, np.roll(indices, 1, axis=1)), axis=-1).reshape(-1, 2)
        counts = np.unique(np.sort(edges, axis=1), axis=0, return_counts=True)[1]
        if np.any(counts != 2):
            raise ValueError(f"{instance.name}: open or non-manifold mesh. Use --shell for two-sided surfaces.")


def solid_mask(triangles: np.ndarray, size: int) -> np.ndarray:
    # One ray per XY column. Tiny unequal offsets avoid double hits on common
    # shared diagonals. Prefix parity of the crossings classifies all Z samples.
    crossings = np.zeros((size + 1, size, size), dtype=bool)
    y, x = np.indices((size, size)) + 0.5
    x += 1.73e-8
    y += 3.17e-8
    for a, b, c in triangles:
        u, v = b - a, c - a
        det = u[0] * v[1] - u[1] * v[0]
        if abs(det) < 1e-14:
            continue
        dx, dy = x - a[0], y - a[1]
        s = (dx * v[1] - dy * v[0]) / det
        t = (dy * u[0] - dx * u[1]) / det
        row, column = np.nonzero((s >= 0) & (t >= 0) & (s + t <= 1))
        z = a[2] + s[row, column] * u[2] + t[row, column] * v[2]
        crossings[np.ceil(z - 0.5).astype(int), row, column] ^= True
    if np.any(crossings.sum(axis=0) % 2):
        raise ValueError("Ambiguous interior. Repair non-manifold geometry or use --shell.")
    return np.cumsum(crossings[:-1], axis=0) % 2 == 1


def mesh_distance(triangles: np.ndarray, size: int, shell: float) -> np.ndarray:
    """Find exact point-triangle distances up to the shader's saturation radius."""
    limit = MAX_DISTANCE + shell
    squared = np.full((size, size, size), limit**2)
    samples = np.arange(size) + 0.5
    for triangle in triangles:
        # Work in the triangle's expanded voxel bounds, never allocate a
        # triangle-count by voxel-count array.
        lower = np.maximum(0, np.floor(triangle.min(axis=0) - limit).astype(int))
        upper = np.minimum(size, np.ceil(triangle.max(axis=0) + limit).astype(int))
        sx, sy, sz = (slice(lo, hi) for lo, hi in zip(lower, upper))
        block = squared[sz, sy, sx]
        xyz = samples[sx][None, None, :], samples[sy][None, :, None], samples[sz][:, None, None]
        a, b, c = triangle
        normal = np.cross(b - a, c - a)
        inside = np.ones(block.shape, dtype=bool)
        for start, end in ((a, b), (b, c), (c, a)):
            edge = end - start
            delta = [axis - v for axis, v in zip(xyz, start)]
            inward = np.cross(normal, edge)
            inside &= sum(d * v for d, v in zip(delta, inward)) >= 0
            t = np.clip(sum(d * v for d, v in zip(delta, edge)) / (edge @ edge), 0, 1)
            edge_dist = sum((d - t * v) ** 2 for d, v in zip(delta, edge))
            np.minimum(block, edge_dist, out=block)
        height = sum((axis - v) * n for axis, v, n in zip(xyz, a, normal))
        np.minimum(block, height**2 / (normal @ normal), out=block, where=inside)
    distance = np.sqrt(squared)
    if shell:
        return distance - shell
    distance[solid_mask(triangles, size)] *= -1
    return distance


def region_bounds(grid: np.ndarray, size: int) -> np.ndarray:
    origin, spacing = grid[:3], grid[3]
    end = origin + spacing * size
    if (not np.isfinite(grid).all() or not 0.0001 <= spacing <= 128
            or not np.isfinite(end).all() or np.any(origin + spacing <= origin)):
        raise ValueError("Unrepresentable world-space grid. Adjust resolution or region bounds.")
    return np.stack((origin, end))


def bake_region(rows: np.ndarray, instances: list[Instance], shell: float) -> np.ndarray:
    size = len(rows) - 1
    low = np.min([i.triangles.min(axis=(0, 1)) for i in instances], axis=0)
    high = np.max([i.triangles.max(axis=(0, 1)) for i in instances], axis=0)
    spacing = max(np.max(high - low) / (size - 4 - 2 * shell), 0.0001)
    # Quantize the grid before evaluating distances so CPU and shader agree.
    metadata = rows[-1].view("<f4").ravel()
    metadata[:3] = (low + high - size * spacing) / 2
    metadata[3] = spacing
    bounds = region_bounds(metadata[:4], size)
    distance = np.full((size, size, size), MAX_DISTANCE)
    material_ids = np.zeros_like(distance, dtype=np.uint8)
    palette = {}
    for instance in instances:
        slot = palette.setdefault(instance.material, len(palette))
        if slot >= 32:
            raise ValueError("More than 32 materials in one SDF region")
        metadata[4 + 6 * slot:10 + 6 * slot] = instance.material
        grid = (instance.triangles - metadata[:3]) / metadata[3]
        field = mesh_distance(grid, size, shell)
        if not np.any(field < 0):
            raise ValueError(f"{instance.name}: no interior samples. Increase resolution or use a smaller region.")
        material_ids[field < distance] = slot
        np.minimum(distance, field, out=distance)
    voxels = rows[:-1].reshape(size, size, size, 4)
    encoded = np.clip(np.rint(distance * 4096) + 32768, 0, 65535).astype(np.uint16)
    voxels[..., 0] = encoded & 255
    voxels[..., 1] = encoded >> 8
    voxels[..., 2] = material_ids
    voxels[..., 3] = 255
    return bounds


def bvh_header(bounds: np.ndarray, width: int) -> np.ndarray:
    """Preorder binary tree using the longest axis to split region centers."""
    header = bytearray(width * 4)
    header[:4] = b"SDF" + bytes([len(bounds)])
    next_node = 0

    def emit(regions: np.ndarray) -> int:
        nonlocal next_node
        index = next_node
        next_node += 1
        low = bounds[regions, 0].min(axis=0)
        high = bounds[regions, 1].max(axis=0)
        if len(regions) == 1:
            links = (255, 255, int(regions[0]))
        else:
            centers = bounds[regions].mean(axis=1)
            order = centers[:, np.argmax(high - low)].argsort(kind="stable")
            left, right = np.array_split(regions[order], 2)
            links = (emit(left), emit(right), 255)
        # Allow for multiply-add rounding differences on the target GPU.
        struct.pack_into("<6f4B", header, 4 + 28 * index, *low, *np.nextafter(high, np.float32(np.inf)), *links, 0)
        return index

    emit(np.arange(len(bounds)))
    return np.frombuffer(header, dtype=np.uint8).reshape(width, 4)


def layout(size: int, count: int) -> tuple[int, int, int]:
    if not 16 <= size <= 64 or not 1 <= count <= 8:
        raise ValueError("Expected a resolution of 16..64 and 1..8 regions")
    shape = (count * (size + 1) + int(count > 1), size * size, 4)
    if np.prod(shape) > MAX_BYTES:
        raise ValueError("SDF exceeds the 2 MiB voxel budget. Reduce resolution or region count.")
    return shape


def region_rows(data: np.ndarray, size: int):
    first = int(len(data) != size + 1)
    for start in range(first, len(data), size + 1):
        yield data[start:start + size + 1]


def verify(texture: dict) -> np.ndarray:
    if (texture["Channels"] != 4 or texture["TexType"] != "TEXTURE_2D" or texture["PixelType"] != "RGBA_INT"
            or texture["UseMipmap"] or texture.get("MipMapCount", 0) > 1 or texture.get("PathTexture")
            or texture.get("Storage") or texture.get("IsFloat")):
        raise ValueError("Expected an inline RGBA8 texture without mipmaps")
    width, height = texture["Width"], texture["Height"]
    size = int(np.sqrt(width))
    count = 1 if height == size + 1 else texture["ColorData"][3]
    if layout(size, count) != (height, width, 4):
        raise ValueError("Invalid grid dimensions")
    raw = np.asarray(texture["ColorData"])
    if raw.dtype.kind not in "iu" or raw.ndim != 1 or np.any((raw < 0) | (raw > 255)):
        raise ValueError("Invalid packed SDF bytes")
    data = raw.astype(np.uint8).reshape(height, width, 4)
    bounds = []
    for rows in region_rows(data, size):
        metadata = rows[-1].view("<f4").ravel()
        bounds.append(region_bounds(metadata[:4], size))
        palette = metadata[4:196].reshape(32, 6)
        if (not np.isfinite(palette).all() or np.any(palette < 0)
                or np.any(palette[:, :3] > 1) or np.any(palette[:, 3:] > 65504)):
            raise ValueError("Invalid material table")
        if np.any(rows[:-1, :, 2] >= 32) or np.any(rows[:-1, :, 3] != 255):
            raise ValueError("Invalid voxel material or alpha")
    if count > 1 and not np.array_equal(data[0], bvh_header(np.asarray(bounds), width)):
        raise ValueError("Region BVH does not match baked grids")
    return data


def bake(args: argparse.Namespace) -> None:
    if not 0 <= args.shell <= 2:
        raise ValueError("Shell half-width must be 0..2 voxels")
    if args.output.suffix != ".texture":
        raise ValueError("Expected a .texture output file")
    material = tuple(args.albedo + args.emissive)
    if not np.isfinite(material).all() or min(material) < 0 or max(args.albedo) > 1 or max(args.emissive) > 65504:
        raise ValueError("Expected finite albedo in [0, 1] and emissive in [0, 65504]")
    selected = args.object + args.region + args.moving
    if len(set(selected)) != len(selected):
        raise ValueError("Choose each object once using --object, --region or --moving")
    if args.source.suffix.lower() == ".json":
        instances = scene_instances(args.source, set(selected), args.mount, material)
    else:
        if selected:
            raise ValueError("Object selection requires a scene JSON")
        instances = [Instance(args.source.stem, str(args.source), np.eye(4), read_mesh(args.source), material)]
    if not instances:
        raise ValueError("No active, visible ModelRenderer objects selected")
    for instance in instances:
        check_mesh(instance, args.shell)
    static = [i for i in instances if not selected or i.name in args.object]
    regions = [static] if static else []
    by_name = {i.name: i for i in instances}
    regions.extend([by_name[name]] for name in args.region)
    settings = []
    for name in args.moving:
        item = by_name[name]
        settings.append({"Region": len(regions), "Object": name, "Model": item.model,
                         "BakeWorld": item.world[:3].ravel().tolist()})
        regions.append([item])
    data = np.zeros(layout(args.size, len(regions)), dtype=np.uint8)
    bounds = []
    for rows, objects in zip(region_rows(data, args.size), regions, strict=True):
        bounds.append(bake_region(rows, objects, args.shell))
    if len(regions) > 1:
        data[0] = bvh_header(np.asarray(bounds), data.shape[1])
    texture = {
        "Width": data.shape[1], "Height": len(data), "Channels": 4,
        "TexType": "TEXTURE_2D", "PixelType": "RGBA_INT", "UseMipmap": False,
        "MinFilter": "NEAREST", "MagFilter": "NEAREST", "ColorData": data.ravel().tolist(),
    }
    packed = json.dumps(texture, separators=(",", ":")).encode()
    if len(packed) > 8 * 1024 * 1024:
        raise ValueError("Cooked texture exceeds 8 MiB")
    verify(json.loads(packed))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(packed)
    print(f"{args.output}: {len(instances)} meshes, {len(regions)} regions, {data.nbytes} bytes RGBA8")
    if settings:
        print(json.dumps({"SdfMovingRegions": settings}, indent=2))


def inspect(args: argparse.Namespace) -> None:
    if args.preview and (args.preview.suffix.lower() != ".png" or args.preview.resolve() == args.source.resolve()):
        raise ValueError("Preview requires a separate .png output path")
    if args.source.stat().st_size > 8 * 1024 * 1024:
        raise ValueError("Cooked texture exceeds 8 MiB")
    data = verify(json.loads(args.source.read_bytes()))
    size = int(np.sqrt(data.shape[1]))
    slices = []
    index = args.z if args.z is not None else size // 2
    if not 0 <= index < size:
        raise ValueError(f"Z slice out of bounds for {size} voxels")
    for region, rows in enumerate(region_rows(data, size)):
        grid = rows[-1].view("<f4").ravel()[:4]
        voxels = rows[:-1].reshape(size, size, size, 4)
        field = (voxels[..., 0].astype(float) + 256.0 * voxels[..., 1] - 32768) / 4096
        print(f"Region {region}: {size}^3, origin={grid[:3]}, spacing={grid[3]:g}, "
              f"distance=[{field.min():g}, {field.max():g}] voxels, interior={np.sum(field < 0)}")
        if args.preview:
            plane = field[index, ::-1]
            intensity = np.clip(np.abs(plane) * 32, 0, 255).astype(np.uint8)
            rgb = np.full((size, size, 3), 255, dtype=np.uint8)
            rgb[:, :, 0] -= intensity * (plane > 0)
            rgb[:, :, 1] -= intensity
            rgb[:, :, 2] -= intensity * (plane < 0)
            slices.append(rgb)
    if args.preview:
        from PIL import Image

        image = Image.fromarray(np.concatenate(slices, axis=1))
        image.resize((size * 8 * len(slices), size * 8), Image.Resampling.NEAREST).save(args.preview, format="PNG")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True)
    cook = commands.add_parser("bake", help="Bake an OBJ or selected ModelRenderer objects from a scene")
    cook.set_defaults(run=bake)
    cook.add_argument("source", type=Path)
    cook.add_argument("output", type=Path)
    cook.add_argument("--size", type=int, default=32, help="Grid side in voxels (16..64)")
    cook.add_argument("--mount", action="append", type=Path, default=[ROOT / "assets/engine", ROOT / "assets/game"],
                      help="Additional content pack root")
    cook.add_argument("--object", action="append", default=[], help="Static object name (repeatable)")
    cook.add_argument("--region", action="append", default=[], help="Static object with its own grid (repeatable)")
    cook.add_argument("--moving", action="append", default=[], help="Object with translation tracking (repeatable)")
    cook.add_argument("--shell", type=float, default=0, help="Half-width in voxels for open surfaces")
    cook.add_argument("--albedo", type=float, nargs=3, default=[0.5] * 3, help="Fallback linear RGB")
    cook.add_argument("--emissive", type=float, nargs=3, default=[0.0] * 3, help="Linear RGB emissive radiance")
    check = commands.add_parser("inspect", help="Verify a cooked atlas and inspect its distance field")
    check.set_defaults(run=inspect)
    check.add_argument("source", type=Path)
    check.add_argument("--preview", type=Path, help="Output a PNG slice for all regions")
    check.add_argument("--z", type=int, help="Slice index (default: central)")
    args = parser.parse_args()
    try:
        args.run(args)
    except (ValueError, OSError, KeyError, IndexError, TypeError, OverflowError) as exc:
        parser.exit(1, f"Mesh SDF: {exc}\n")


if __name__ == "__main__":
    main()
