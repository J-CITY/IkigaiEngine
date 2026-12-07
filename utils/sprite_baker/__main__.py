"""Command line entry point for the offline Sprite Baker."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

from . import config, pipeline
from .preview import preview


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    for name, description in [
        ("inspect", "List objects, armatures, bones, materials, actions and NLA tracks"),
        ("bake", "Render the recipe and publish all exports"),
        ("export", "Repack cached frames without Blender"),
        ("preview", "Create contact sheets and animated WebP from cached frames"),
    ]:
        command = commands.add_parser(name, help=description)
        command.add_argument("path", type=Path, help="model" if name == "inspect" else "recipe JSON")
        if name in ("inspect", "bake"):
            command.add_argument("--blender", help="Blender executable (also configurable via BLENDER)")
    args = parser.parse_args()
    path = args.path.resolve()
    try:
        if args.command == "inspect":
            with tempfile.TemporaryDirectory() as temporary:
                result = pipeline.run_blender(args.blender, "inspect", config.source_path(path),
                                              Path(temporary) / "inventory.json")
                print(json.dumps(result, indent=2, ensure_ascii=False))
            return
        recipe = config.load(path, require_source=args.command == "bake")
        cache = pipeline.cache_for(path)
        with pipeline.exclusive(cache):
            if args.command == "bake":
                manifest = pipeline.bake(recipe, cache, args.blender)
            else:
                manifest = pipeline.load_capture(recipe, cache)
            if args.command == "preview":
                preview(manifest, cache, recipe.fps)
            else:
                pipeline.export_all(recipe, cache, manifest)
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Sprite Baker: {error}\n")


if __name__ == "__main__":
    main()
