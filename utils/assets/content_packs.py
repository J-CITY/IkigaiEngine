"""Stage the engine, game and platform-selected content packs for a build."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import stat
import sys
import tempfile


PLATFORMS = ("windows", "linux", "macos", "ios", "web", "android", "quest")
STAGE_MARKER = ".ikigai-content-stage"
IGNORED = {".git", ".gitignore", ".gitattributes", ".ikigai-assets-stamp.json", "desktop.ini", ".DS_Store", "Thumbs.db"}
# Local demos and the nested Epic sample can be used locally but never published.
DRIVE_EXCLUDED_DIRS = ("demo_adam", "demo_time_ghost", "game-animation-sample")


def excluded_from_drive(path: str) -> bool:
    return any(part.casefold() in DRIVE_EXCLUDED_DIRS for part in path.replace("\\", "/").split("/"))


def is_link(path: Path) -> bool:
    """Recognize symlinks and Windows junctions, including broken links."""
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def asset_files(directory: Path, *, for_drive=False):
    if is_link(directory):
        raise ValueError(f"Content directory must not be a link: {directory}")
    if not directory.exists():
        return
    for current, dirs, files in os.walk(directory):
        at = Path(current)
        dirs[:] = sorted(set(dirs) - IGNORED)
        if for_drive:
            dirs[:] = [name for name in dirs if not excluded_from_drive(name)]
        for name in dirs:
            if is_link(at / name):
                raise ValueError(f"Content directory must not be a link: {at / name}")
        for name in sorted(set(files) - IGNORED):
            file = at / name
            if is_link(file) or not file.is_file():
                raise ValueError(f"Expected a regular content file: {file}")
            yield file


def read_packs(root: Path, *, for_drive=False) -> dict:
    packs = {}
    pack_root = root / "assets_packs"
    if is_link(pack_root):
        raise ValueError(f"Content directory must not be a link: {pack_root}")
    if not pack_root.is_dir():
        return packs
    for directory in sorted(pack_root.iterdir()):
        if for_drive and excluded_from_drive(directory.name):
            continue
        descriptor = directory / "pack.json"
        if not descriptor.is_file():
            continue
        if is_link(directory) or is_link(descriptor):
            raise ValueError(f"Content descriptor must not be a link: {descriptor}")
        data = json.loads(descriptor.read_text(encoding="utf-8"))
        if not isinstance(data, dict) or data.get("id") != directory.name:
            raise ValueError(f"Pack id must match its directory name: {descriptor}")
        platforms = data.get("platforms")
        if not isinstance(platforms, list) or any(name not in (*PLATFORMS, "*") for name in platforms):
            raise ValueError(f"Invalid pack platforms: {descriptor}")
        requires = data.get("requires")
        if not isinstance(requires, list) or any(not isinstance(name, str) or not name for name in requires):
            raise ValueError(f"Invalid pack requirements: {descriptor}")
        packs[directory.name] = data
    return packs


def resolve_packs(packs: dict, requested) -> list[str]:
    selected = set()
    visiting = set()
    ordered = []

    def select(pack_id: str):
        if pack_id in selected:
            return
        if pack_id in visiting:
            raise ValueError(f"Cycle in content pack requirements at {pack_id}")
        visiting.add(pack_id)
        for dependency in packs[pack_id]["requires"]:
            if dependency not in packs:
                raise ValueError(f"Content pack {pack_id} requires absent pack {dependency}")
            select(dependency)
        visiting.remove(pack_id)
        selected.add(pack_id)
        ordered.append(pack_id)

    for pack_id in requested:
        if pack_id not in packs:
            raise ValueError(f"Unknown content pack: {pack_id}")
        select(pack_id)
    return ordered


def select_packs(packs: dict, platform: str) -> list[str]:
    requested = [name for name, data in packs.items() if platform in data["platforms"] or "*" in data["platforms"]]
    # Native/Web mounting scans pack directories in alphabetical order.
    return sorted(resolve_packs(packs, requested))


def copy_tree(source: Path, destination: Path):
    destination.mkdir(parents=True, exist_ok=True)
    for file in asset_files(source):
        target = destination / file.relative_to(source)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(file, target)


def stage(root: Path, destination: Path, platform: str, layout: str, *, delivery=None):
    root = root.resolve()
    if is_link(destination):
        raise ValueError(f"Stage destination must not be a link: {destination}")
    destination = destination.resolve()
    for source in (root / "assets", root / "assets_packs"):
        source = source.resolve()
        if source.is_relative_to(destination) or destination.is_relative_to(source):
            raise ValueError(f"Stage destination overlaps production assets: {destination}")
    if destination.exists() and (
        not destination.is_dir()
        or (any(destination.iterdir()) and not (destination / STAGE_MARKER).is_file())
    ):
        raise ValueError(f"Stage destination is not an empty or previously staged directory: {destination}")

    pack_ids = select_packs(read_packs(root), platform)
    assets = root / "assets"
    if is_link(assets) or not (assets / "engine").is_dir():
        raise ValueError(f"Expected engine assets in {assets / 'engine'}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    scratch = Path(tempfile.mkdtemp(prefix=".ikigai-content-", dir=destination.parent))
    staged = scratch / "staged"
    previous = scratch / "previous"
    published = False
    try:
        asset_output = staged / "assets" if layout == "repo" else staged
        pack_output = staged / ("assets_packs" if layout == "repo" else "packs")
        for subtree in ("engine", "game"):
            copy_tree(assets / subtree, asset_output / subtree)
        pack_output.mkdir(parents=True)
        for pack_id in pack_ids:
            copy_tree(root / "assets_packs" / pack_id, pack_output / pack_id)
        if layout == "apk":
            # The first virtual root mounted on Android and Quest is assets/engine.
            (staged / "engine" / "content_packs.json").write_text(json.dumps(pack_ids) + "\n", encoding="utf-8")
        if delivery is not None:
            if __package__:
                from .asset_delivery import apply_cooked_overlay
            else:
                from asset_delivery import apply_cooked_overlay

            apply_cooked_overlay(staged, layout, pack_ids, delivery)
        (staged / STAGE_MARKER).touch()

        if destination.exists():
            destination.rename(previous)
        try:
            staged.rename(destination)
            published = True
        except OSError:
            if previous.exists() and not destination.exists():
                previous.rename(destination)
            raise
    finally:
        # A failed rollback must leave the saved stage recoverable.
        if published or not previous.exists():
            shutil.rmtree(scratch)
    status = f"Staged {platform} content in {destination} ({len(pack_ids)} packs)"
    if delivery is None:
        print(status)
    else:
        print(status, file=sys.stderr, flush=True)


def iter_drive_archive(root_dir):
    """Archive Drive-owned bytes, keeping tracked pack descriptors in the repo."""
    root = Path(root_dir)
    game = root / "assets" / "game"
    for file in asset_files(game, for_drive=True):
        yield file, (Path("game") / file.relative_to(game)).as_posix()
    if (root / "assets_packs" / "binaries.lock.json").is_file():
        return
    for pack_id in read_packs(root, for_drive=True):
        if not pack_id.startswith("demo_"):
            continue
        pack = root / "assets_packs" / pack_id
        for file in asset_files(pack, for_drive=True):
            if file != pack / "pack.json":
                yield file, file.relative_to(root).as_posix()


# Drive folders created before pack separation store these files under game/.
LEGACY_DEMO_PATHS = {
    "demo_bistro": ("models/bistro", "scenes/rendering/geometry-bistro.json"),
    "demo_sponza": (
        "models/sponza", "models/sponza.obj", "models/sponza.mtl", "scenes/rendering/geometry-sponza.json"
    ),
    "demo_third_person": ("third-person",),
    "demo_pica_pica": ("models/pica_pica", "materials/pica-pica-demo", "shaders/pica-pica-demo", "textures/pica-pica-demo"),
    "demo_meshes": ("models/dancing_vampire.dae", "models/dragon.obj", "models/utah_teapot.obj"),
}

STARTUP_MODEL = Path("models/RunForward.dae")
LOCAL_ARCHIVE = Path("local/asset-archive")


def merge_drive_payload(payload, root_dir, mirror=False):
    """Import only game data and known demo payloads from Drive."""
    payload = Path(payload)
    root = Path(root_dir)
    game = payload / "game"
    packs = payload / "assets_packs"
    if payload.name == "assets" and not packs.exists():
        packs = payload.parent / "assets_packs"
    targets = {"game": root / "assets" / "game"}
    separate_packs = (root / "assets_packs" / "binaries.lock.json").is_file()
    targets.update({
        pack_id: root / "assets_packs" / pack_id
        for pack_id in read_packs(root) if not separate_packs and pack_id.startswith("demo_")
    })
    incoming = {name: {} for name in targets}
    for file in asset_files(game):
        relative = file.relative_to(game)
        name = next((
            pack_id for pack_id, prefixes in LEGACY_DEMO_PATHS.items()
            if any(relative.is_relative_to(prefix) for prefix in prefixes)
        ), "game")
        if name in incoming:
            incoming[name][relative] = file
    for name in targets:
        if name == "game":
            continue
        pack = packs / name
        for file in asset_files(pack):
            relative = file.relative_to(pack)
            if relative == Path("pack.json"):
                continue
            # Older Drive snapshots stored the startup model in a desktop-only pack.
            if name == "demo_meshes" and relative == STARTUP_MODEL:
                incoming["game"].setdefault(relative, file)
            else:
                incoming[name][relative] = file
    if not any(incoming.values()):
        raise ValueError(f"Drive payload contains no game or demo content: {payload}")
    for name, files in incoming.items():
        if not files:
            continue
        target = targets[name]
        if is_link(target.parent):
            raise ValueError(f"Asset root must not be a link: {target.parent}")
        existing = list(asset_files(target))
        for relative, source in files.items():
            destination = target / relative
            # Leave locally archived assets out of loose mounts and build stages.
            # Copying an asset back to its original path opts it in again.
            archived = root / LOCAL_ARCHIVE / destination.relative_to(root)
            if archived.is_file() and not destination.exists():
                continue
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, destination)
        if mirror:
            for file in existing:
                relative = file.relative_to(target)
                if relative not in files and not (name != "game" and relative == Path("pack.json")):
                    file.unlink()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    stage_parser = commands.add_parser("stage", help="stage assets in repo or APK layout")
    stage_parser.add_argument("--platform", choices=PLATFORMS, required=True)
    stage_parser.add_argument("--layout", choices=("repo", "apk"), required=True)
    stage_parser.add_argument("--dest", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        delivery_file = os.environ.get("IKIGAI_DELIVERY_OVERLAY")
        delivery = json.loads(Path(delivery_file).read_text(encoding="utf-8")) if delivery_file else None
        stage(Path(__file__).resolve().parents[2], args.dest, args.platform, args.layout, delivery=delivery)
    except (ValueError, OSError) as error:
        parser.exit(1, f"Cannot stage content: {error}\n")


if __name__ == "__main__":
    main()
