"""Build, publish and install the binary payloads of optional engine packs."""

import argparse
from contextlib import contextmanager
import json
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

PACKS = Path(__file__).resolve().parents[1]
ROOT = PACKS.parent
sys.path.insert(0, str(ROOT))

from utils.assets import content_packs, sync_assets as drive


LOCK = PACKS / "binaries.lock.json"
CACHE = ROOT / "utils" / ".pack" / "binaries"
SUFFIXES = set("""
    .png .jpg .jpeg .webp .bmp .gif .tga .tif .tiff .hdr .exr .dds .ktx .ktx2 .ppm
    .fbx .glb .gltf .bin .vmesh .blend .skel .spine .mesh .obj .dae
    .wav .ogg .mp3 .flac .mp4 .webm .ttf .otf .woff .woff2 .spv
""".split())


def binary(path):
    if path.suffix.lower() in SUFFIXES:
        return True
    # Include unfamiliar binary formats without treating every unknown file as a payload.
    with path.open("rb") as stream:
        return b"\0" in stream.read(8192)


def write_json(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=path.parent) as work:
        temp = Path(work) / "pending.json"
        drive.write_json(temp, data)
        temp.replace(path)


def payload_path(base, name):
    path = PurePosixPath(name)
    if (not path.parts or path.is_absolute() or path.as_posix() != name or "\\" in name
            or ":" in name or any(p.startswith(".") or p.endswith((" ", ".")) for p in path.parts)
            or PureWindowsPath(name).is_reserved() or name.casefold() == "pack.json"):
        raise ValueError(f"Invalid archive path: {name}")
    target = base
    for part in path.parts:
        target = target / part
        if content_packs.is_link(target):
            raise ValueError(f"Refusing linked destination: {target}")
    return target


def inventory(directory):
    files = {}
    for path in content_packs.asset_files(directory):
        name = path.relative_to(directory).as_posix()
        if any(part.startswith(".") for part in Path(name).parts) or not binary(path):
            continue
        payload_path(directory, name)
        files[name] = drive.file_sha256(path)
    return files


def archive_path(cache, pack_id, entry):
    digest = entry["sha256"]
    if not re.fullmatch("[0-9a-f]{64}", digest):
        raise ValueError(f"Invalid SHA-256 for {pack_id}")
    return cache / f"{pack_id}-{digest}.zip"


def build(cache, pack_id, previous):
    directory = PACKS / pack_id
    files = inventory(directory)
    missing = set(previous.get("files", {})) - files.keys()
    if missing:
        raise ValueError(f"{pack_id}: missing previously packed files, e.g. {min(missing)}. Install first.")
    if not files:
        return None
    if files == previous.get("files"):
        cached = archive_path(cache, pack_id, previous)
        if cached.is_file() and drive.file_sha256(cached) == previous["sha256"]:
            return previous
    with tempfile.TemporaryDirectory(dir=cache) as work:
        temp = Path(work) / "payload.zip"
        with zipfile.ZipFile(temp, "w") as archive:
            for name in sorted(files):
                source = directory / name
                info = zipfile.ZipInfo(name)
                info.create_system = 3
                info.external_attr = 0o100644 << 16
                info.file_size = source.stat().st_size
                if source.suffix.lower() != ".vmesh":
                    info.compress_type = zipfile.ZIP_DEFLATED
                with source.open("rb") as src, archive.open(info, "w") as dst:
                    shutil.copyfileobj(src, dst, 1024 * 1024)
                if drive.file_sha256(source) != files[name]:
                    raise RuntimeError(f"{source} changed during packaging")
        digest = drive.file_sha256(temp)
        entry = {
            "version": previous.get("version", 0) + 1,
            "sha256": digest,
            "sizeBytes": temp.stat().st_size,
            "driveFileId": "",
            "files": files,
        }
        temp.replace(archive_path(cache, pack_id, entry))
        return previous if previous.get("sha256") == digest else entry


def upload(archive):
    exe = drive.rclone_exe()
    config = drive.read_remote_config(ROOT)
    remote = drive.resolve_rclone_remote(exe, config)
    spec, extra = drive.rclone_target(drive.load_source(ROOT), config, remote)
    folder = spec.rstrip("/") + ("" if spec.endswith(":") else "/") + "pack-binaries"
    drive.run_rclone(exe, ["copy", str(archive), folder, "--immutable", *extra])
    file_id = drive.drive_file_id(exe, folder, extra, archive.name)
    if not file_id:
        raise RuntimeError(f"Cannot resolve Drive ID for {archive.name}")
    return file_id


def obtain(cache, pack_id, entry):
    archive = archive_path(cache, pack_id, entry)
    if archive.is_file() and drive.file_sha256(archive) == entry["sha256"]:
        return archive
    if not entry["driveFileId"]:
        raise ValueError(f"{archive.name} is missing or invalid and has no published Drive ID")
    drive.ensure_gdown()
    with tempfile.TemporaryDirectory(dir=cache) as work:
        temp = Path(work) / archive.name
        drive.download_file(entry["driveFileId"], str(temp))
        if drive.file_sha256(temp) != entry["sha256"]:
            raise ValueError(f"SHA-256 mismatch for {archive.name}")
        temp.replace(archive)
    return archive


def installed_files(directory, entry):
    hashes = {}
    for name in entry["files"]:
        path = payload_path(directory, name)
        if path.is_file():
            hashes[name] = drive.file_sha256(path)
    return hashes


def install(cache, pack_id, entry):
    directory = PACKS / pack_id
    stamp = PACKS / ".installed" / f"{pack_id}.json"
    previous = drive.read_json(stamp) if stamp.exists() else {}
    current = installed_files(directory, entry)
    expected = entry["files"]
    if len({name.casefold() for name in expected}) != len(expected):
        raise ValueError(f"{pack_id}: case-insensitive path collision")
    if current == expected:
        if previous != expected:
            write_json(stamp, expected)
        return
    for name, digest in current.items():
        if digest not in (expected[name], previous.get(name)):
            raise ValueError(f"Local changes in {directory / name}. Back up or move this file first.")

    with tempfile.TemporaryDirectory(dir=PACKS, prefix=".install-") as work:
        scratch = Path(work)
        with zipfile.ZipFile(obtain(cache, pack_id, entry)) as archive:
            names = archive.namelist()
            if set(names) != expected.keys() or len(names) != len(expected):
                raise ValueError(f"{pack_id}: archive entries differ from the manifest")
            for name in names:
                path = payload_path(scratch / "new", name)
                path.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(name) as src, path.open("xb") as dst:
                    shutil.copyfileobj(src, dst, 1024 * 1024)
                if not binary(path) or drive.file_sha256(path) != expected[name]:
                    raise ValueError(f"{pack_id}: unexpected content for {name}")

        changed = []
        try:
            for name in names:
                if current.get(name) == expected[name]:
                    continue
                target = payload_path(directory, name)
                target.parent.mkdir(parents=True, exist_ok=True)
                backup = scratch / "old" / name
                if target.exists():
                    if not target.is_file() or drive.file_sha256(target) != current.get(name):
                        raise ValueError(f"Destination changed: {target}")
                    backup.parent.mkdir(parents=True, exist_ok=True)
                    target.replace(backup)
                changed.append((target, backup))
                (scratch / "new" / name).replace(target)
            write_json(stamp, expected)
        except BaseException:
            for target, backup in reversed(changed):
                if backup.exists():
                    backup.replace(target)
                else:
                    target.unlink(missing_ok=True)
            raise


@contextmanager
def exclusive():
    marker = PACKS / ".sync.lock"
    try:
        marker.touch(exist_ok=False)
    except FileExistsError:
        raise RuntimeError(f"Another sync may be active. Check {marker}") from None
    try:
        yield
    finally:
        marker.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["pack", "push", "install", "status", "verify"])
    parser.add_argument("packs", nargs="*", help="Pack IDs including their dependencies")
    parser.add_argument("--all", action="store_true", help="Select all packs")
    parser.add_argument("--cache", type=Path, default=CACHE, help="Local ZIP directory")
    args = parser.parse_args()
    if args.all and args.packs:
        parser.error("Use either pack IDs or --all")
    if not args.packs and not args.all and args.action in ("install", "push"):
        parser.error("Specify pack IDs or --all")
    packs = content_packs.read_packs(ROOT)
    selected = content_packs.resolve_packs(packs, args.packs or packs)
    tracked = set()
    if (PACKS / ".git").exists():
        paths = subprocess.check_output(["git", "ls-files", "-z"], cwd=PACKS)
        tracked = {path.casefold() for path in paths.decode("utf-8").split("\0")}
    cache = args.cache.resolve()
    if cache.is_relative_to(PACKS) or cache.is_relative_to(ROOT / "assets"):
        parser.error("Keep the archive cache outside resource roots")
    with exclusive():
        manifest = drive.read_json(LOCK) if LOCK.exists() else {"schemaVersion": 1, "packs": {}}
        if manifest["schemaVersion"] != 1:
            raise ValueError("Unsupported binaries.lock.json schema")
        entries = manifest["packs"]
        for name in selected:
            for path in entries.get(name, {}).get("files", {}):
                if f"{name}/{path}".casefold() in tracked:
                    raise ValueError(f"Archive overlaps a Git file: {name}/{path}")
        if args.action in ("pack", "push", "install"):
            cache.mkdir(parents=True, exist_ok=True)
        failed = False
        for name in selected:
            entry = entries.get(name)
            if args.action in ("pack", "push"):
                entry = build(cache, name, entry or {})
                if entry:
                    if any(f"{name}/{path}".casefold() in tracked for path in entry["files"]):
                        raise ValueError(f"{name}: binary files must be removed from the Git index before packing")
                    if args.action == "push" and not entry["driveFileId"]:
                        entry["driveFileId"] = upload(archive_path(cache, name, entry))
                    entries[name] = entry
                    write_json(LOCK, manifest)
            if not entry:
                print(f"{name}: no archive")
                continue
            print(f"{name}: v{entry['version']}, {entry['sizeBytes']:,} bytes, "
                  f"{'Drive' if entry['driveFileId'] else 'local'}")
            if args.action == "install":
                install(cache, name, entry)
            if args.action in ("status", "verify"):
                current = installed_files(PACKS / name, entry)
                if current == entry["files"]:
                    print("  available")
                else:
                    failed = True
                    print("  outdated or incomplete" if current else "  not installed")
        if failed and args.action == "verify":
            raise SystemExit(1)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        sys.exit(str(error))
