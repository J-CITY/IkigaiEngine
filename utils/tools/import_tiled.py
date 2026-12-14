"""Convert finite orthogonal Tiled JSON maps into IkigaiEngine scenes."""
import argparse
import json
from pathlib import Path


def vector(x, y, z=None):
    result = {"X": x, "Y": y}
    if z is not None:
        result["Z"] = z
    return result


def scene_object(name, index, x, y, *components):
    transform = dict(TransformComponentType="TransformComponent",
                     LocalPosition=vector(x, y, 0), LocalRotation=vector(0, 0, 0),
                     LocalScale=vector(1, 1, 1))
    return dict(Name=name, Id=index, ParentId=-1, IsActive=True, IsVisible=True,
                Components=[transform, *components])


def convert(document, texture):
    if document.get("infinite") or document["orientation"] != "orthogonal":
        raise ValueError("Expected a finite orthogonal map")
    if len(document["tilesets"]) != 1 or "source" in document["tilesets"][0]:
        raise ValueError("Embed one regular atlas tileset in the map")
    atlas = document["tilesets"][0]
    tw, th = document["tilewidth"], document["tileheight"]
    cols, count = atlas["columns"], atlas["tilecount"]
    if (min(cols, count, tw, th) < 1 or count > 65535 or count % cols or
            atlas["firstgid"] < 1 or atlas.get("spacing") or
            atlas.get("margin") or atlas.get("tileoffset") or
            (atlas["tilewidth"], atlas["tileheight"]) != (tw, th) or
            (atlas["imagewidth"], atlas["imageheight"]) != (cols * tw, count // cols * th)):
        raise ValueError("Expected a tightly packed, rectangular atlas matching the cell size")
    tiles = [dict(Frame=i) for i in range(count)]
    for item in atlas.get("tiles", []):
        props = {prop["name"]: prop["value"] for prop in item.get("properties", [])}
        if not 0 <= item["id"] < count:
            raise ValueError("Tile property references a missing frame")
        tile = tiles[item["id"]]
        tile.update(Solid=props.get("Solid", False), Cost=props.get("Cost", 1))
        animation = item.get("animation")
        if animation:
            duration = animation[0]["duration"]
            start = animation[0]["tileid"]
            if (duration <= 0 or start < 0 or start + len(animation) > count or
                    any(frame["duration"] != duration or frame["tileid"] != start + i
                        for i, frame in enumerate(animation))):
                raise ValueError("Tile animations need consecutive frames of equal duration")
            tile.update(Frame=start, Frames=len(animation), FPS=1000 / duration)
    width, height = document["width"] * tw, document["height"] * th
    camera = dict(CameraComponentType="CameraComponent", Mode="PERSPECTIVE", Fov=45,
                  Near=0.1, Far=100, Size=6, GeometryCulling=False,
                  GeometryBVHCulling=False, LightCulling=False)
    view = dict(Camera2DComponentType="Camera2DComponent", ReferenceHeight=height)
    objects = [scene_object("Camera", 1, width / 2, height / 2, camera, view)]
    for order, layer in enumerate(document["layers"]):
        if layer["type"] != "tilelayer" or not isinstance(layer.get("data"), list):
            raise ValueError("Use flat tile layers with JSON arrays of tile IDs")
        if (min(layer["width"], layer["height"]) < 1 or
                len(layer["data"]) != layer["width"] * layer["height"] or
                len(layer["data"]) > 16777216):
            raise ValueError("Invalid layer dimensions")
        cells = [gid - atlas["firstgid"] + 1 if gid else 0 for gid in layer["data"]]
        if any(gid and not 1 <= cell <= count for gid, cell in zip(layer["data"], cells)):
            raise ValueError("Unknown or flipped tile ID")
        alpha = layer.get("opacity", 1)
        props = {prop["name"]: prop["value"] for prop in layer.get("properties", [])}
        data = dict(TileMapComponentType="TileMapComponent", Texture=texture,
                    Columns=cols, Rows=count // cols, Width=layer["width"], Height=layer["height"],
                    CellSize=vector(tw, th), Tiles=tiles, Cells=cells, Layer=order,
                    Tint=dict(X=1, Y=1, Z=1, W=alpha), Collision=props.get("Collision", False))
        x = layer.get("offsetx", 0) + layer.get("x", 0) * tw
        y = layer.get("offsety", 0) + layer.get("y", 0) * th
        obj = scene_object(layer["name"], order + 2, x, y, data)
        obj["IsVisible"] = layer.get("visible", True)
        objects.append(obj)
    return dict(RenderPipeline="/renderPipeline/vector-sdf.json", Objects=objects)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("map", type=Path)
    parser.add_argument("scene", type=Path)
    parser.add_argument("--texture", required=True, help="Virtual path of the atlas texture")
    args = parser.parse_args()
    if not args.texture.startswith("/") or args.map.resolve() == args.scene.resolve():
        parser.error("Choose a virtual texture path and a separate scene file")
    result = convert(json.loads(args.map.read_text(encoding="utf-8-sig")), args.texture)
    args.scene.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
