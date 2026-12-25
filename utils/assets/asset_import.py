"""Author PNG import recipes and cook them into verified, reusable VFS files."""

from __future__ import annotations

from contextlib import contextmanager
from dataclasses import dataclass, field, replace
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import tempfile

if __package__:
    from .content_packs import PLATFORMS, asset_files, is_link, read_packs, select_packs
else:
    from content_packs import PLATFORMS, asset_files, is_link, read_packs, select_packs


RECIPE_SUFFIX = ".import.json"
RECIPE_VERSION = 1
CACHE_VERSION = 1
COOKER_SOURCE = Path(__file__).with_name("cook_texture.py")


class ImportIssue(ValueError):
    def __init__(self, code: str, path: str, message: str):
        super().__init__(f"{path}: {message}")
        self.diagnostic = {"code": code, "path": path, "message": message, "severity": "error"}


@dataclass(frozen=True)
class Recipe:
    source: str
    output: str
    floor: int = 128
    repeat: bool = False
    published: dict[str, str] = field(default_factory=dict)

    def encode(self) -> dict:
        return {
            "version": RECIPE_VERSION,
            "importer": "png",
            "source": self.source,
            "output": self.output,
            "floor": self.floor,
            "repeat": self.repeat,
            "published": self.published,
        }


@dataclass(frozen=True)
class AssetFile:
    virtual: str
    owner: str
    path: Path


@dataclass(frozen=True)
class Work:
    source: AssetFile
    recipe: Recipe
    sidecar: AssetFile | None
    sidecar_hash: str | None
    width: int
    height: int

    def paths(self) -> dict[str, int | None]:
        """Map outputs to the mip byte sizes consumed by TextureStreaming::openMip."""
        outputs = {self.recipe.output: None}
        width, height = self.width, self.height
        while True:
            outputs[_mip_path(self.recipe.output, len(outputs) - 1)] = 4 * width * height
            if max(width, height) <= self.recipe.floor:
                return outputs
            width, height = max(1, width // 2), max(1, height // 2)


def _json_bytes(value: dict) -> bytes:
    return (json.dumps(value, ensure_ascii=False, sort_keys=True, indent=2) + "\n").encode("utf-8")


def _digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as handle:
        for data in iter(lambda: handle.read(1024 * 1024), b""):
            result.update(data)
    return result.hexdigest()


def _png_path(source: str) -> str:
    if not isinstance(source, str) or not source.startswith("/"):
        raise ValueError("Expected an absolute VFS path such as /textures/example.png")
    parts = source[1:].split("/")
    if any(part in {"", ".", ".."} for part in parts) or any(
        char in '\\:*?"<>|' or ord(char) < 32 or ord(char) == 127 for char in source
    ):
        raise ValueError("Expected a portable VFS path without empty or relative segments")
    if PurePosixPath(source).suffix.lower() != ".png":
        raise ValueError("Only PNG sources are supported")
    return source


def _output_path(source: str) -> str:
    return PurePosixPath(source).with_suffix(".texture").as_posix()


def _mip_path(output: str, level: int) -> str:
    return PurePosixPath(output).with_suffix(f".mip{level}.rgba8").as_posix()


def _settings(floor: int, repeat: bool) -> None:
    if type(floor) is not int or not 1 <= floor <= 16384:
        raise ValueError("floor must be an integer in [1, 16384]")
    if type(repeat) is not bool:
        raise ValueError("repeat must be a boolean")


def _read_recipe(sidecar: AssetFile) -> tuple[Recipe, str]:
    data = sidecar.path.read_bytes()
    raw = json.loads(data.decode("utf-8"))
    if type(raw) is not dict or type(raw.get("version")) is not int or raw["version"] != RECIPE_VERSION:
        raise ValueError(f"Expected PNG import recipe version {RECIPE_VERSION}")
    if set(raw) - {"version", "importer", "source", "output", "floor", "repeat", "published"}:
        raise ValueError("Unknown import recipe fields")
    if raw.get("importer") != "png":
        raise ValueError("Expected importer 'png'")
    source = _png_path(raw.get("source"))
    output = _output_path(source)
    if sidecar.virtual != source + RECIPE_SUFFIX or raw.get("output") != output:
        raise ValueError("Recipe must be next to its PNG and output a sibling .texture")
    floor, repeat = raw.get("floor", 128), raw.get("repeat", False)
    _settings(floor, repeat)
    published = raw.get("published", {})
    allowed = {output, *(_mip_path(output, index) for index in range(15))}
    if type(published) is not dict or any(
        key not in allowed or not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest)
        for key, digest in published.items()
    ):
        raise ValueError("Invalid published files or checksums in import recipe")
    return Recipe(source, output, floor, repeat, published), hashlib.sha256(data).hexdigest()


def _catalog(root: Path, platform: str) -> dict[str, list[AssetFile]]:
    if platform not in PLATFORMS:
        raise ValueError(f"Unknown platform: {platform}")
    owners = ["assets/engine", "assets/game"]
    owners.extend(f"assets_packs/{name}" for name in select_packs(read_packs(root), platform))
    if is_link(root / "assets"):
        raise ValueError(f"Content directory must not be a link: {root / 'assets'}")
    entries: dict[str, list[AssetFile]] = {}
    for owner in owners:
        base = root / owner
        for path in asset_files(base):
            virtual = "/" + path.relative_to(base).as_posix()
            entries.setdefault(virtual.casefold(), []).append(AssetFile(virtual, owner, path))
    return entries


def _source(entries: dict[str, list[AssetFile]], source: str) -> AssetFile:
    found = entries.get(source.casefold(), [])
    if not found:
        raise ImportIssue("asset.import.missing", source, "PNG is absent from the content selected for this platform")
    if len(found) > 1:
        owners = ", ".join(sorted(row.owner for row in found))
        raise ImportIssue("asset.import.duplicate", source, f"PNG has multiple candidate files in {owners}")
    if found[0].virtual != source:
        raise ImportIssue("asset.import.path", source, f"Use the exact resource path {found[0].virtual}")
    return found[0]


def _inspect_png(source: AssetFile) -> tuple[int, int]:
    try:
        from PIL import Image
    except ImportError as error:
        raise ImportIssue("asset.import.tool", source.virtual, "Pillow is required. Install the project's content extra.") from error

    try:
        with source.path.open("rb") as handle:
            header = handle.read(25)
            handle.seek(0)
            with Image.open(handle, formats=("PNG",)) as png:
                width, height = png.size
                if not (0 < width <= 16384 and 0 < height <= 16384) or len(header) < 25 or header[24] > 8:
                    raise ValueError("Expected a PNG with up to 8 bits per channel and dimensions up to 16384")
                png.verify()
        return width, height
    except (ValueError, OSError, SyntaxError, Image.DecompressionBombError) as error:
        raise ImportIssue("asset.import.png", source.virtual, f"Invalid PNG. {error}") from error


def _recipe(entries: dict[str, list[AssetFile]], source: AssetFile) -> tuple[Recipe, AssetFile | None, str | None]:
    expected = source.virtual + RECIPE_SUFFIX
    found = entries.get(expected.casefold(), [])
    if not found:
        return Recipe(source.virtual, _output_path(source.virtual)), None, None
    if len(found) != 1 or found[0].virtual != expected or found[0].owner != source.owner:
        raise ImportIssue("asset.import.recipe", expected, "Recipe must be unique and use the same VFS spelling and owner as its PNG")
    sidecar = found[0]
    try:
        recipe, digest = _read_recipe(sidecar)
        return recipe, sidecar, digest
    except (ValueError, OSError) as error:
        raise ImportIssue("asset.import.recipe", expected, str(error)) from error


def _prepare(
    entries: dict[str, list[AssetFile]], source: str, floor: int | None = None, repeat: bool | None = None,
) -> Work:
    try:
        source = _png_path(source)
    except ValueError as error:
        raise ImportIssue("asset.import.path", source, str(error)) from error
    resolved = _source(entries, source)
    recipe, sidecar, sidecar_hash = _recipe(entries, resolved)
    recipe = replace(recipe, floor=recipe.floor if floor is None else floor, repeat=recipe.repeat if repeat is None else repeat)
    try:
        _settings(recipe.floor, recipe.repeat)
    except ValueError as error:
        raise ImportIssue("asset.import.settings", source, str(error)) from error
    width, height = _inspect_png(resolved)
    return Work(resolved, recipe, sidecar, sidecar_hash, width, height)


def _conflicts(work: Work, entries: dict[str, list[AssetFile]]) -> None:
    for virtual in sorted(set(work.paths()) | work.recipe.published.keys()):
        present = entries.get(virtual.casefold(), [])
        if not present:
            continue
        if len(present) != 1 or present[0].owner != work.source.owner or present[0].virtual != virtual:
            raise ImportIssue("asset.import.output_conflict", virtual, "Output collides with another file or asset owner")
        expected = work.recipe.published.get(virtual)
        if not expected or _digest(present[0].path) != expected:
            raise ImportIssue("asset.import.output_conflict", virtual, "Output is an authored or modified file")


def _work(root: Path, platform: str, source: str | None) -> tuple[list[Work], list[ImportIssue]]:
    try:
        entries = _catalog(root, platform)
    except (ValueError, OSError) as error:
        return [], [ImportIssue("asset.import.catalog", "/", str(error))]
    sources = {source} if source is not None else {
        entry.virtual[:-len(RECIPE_SUFFIX)]
        for candidates in entries.values()
        for entry in candidates
        if entry.virtual.lower().endswith(".png" + RECIPE_SUFFIX)
    }
    work, issues, producers = [], [], {}
    for candidate in sorted(sources):
        try:
            item = _prepare(entries, candidate)
            _conflicts(item, entries)
            for virtual in item.paths():
                producer = producers.get(virtual.casefold())
                if producer is not None:
                    raise ImportIssue("asset.import.output_conflict", virtual, f"Both {producer} and {candidate} produce this path")
            producers.update((virtual.casefold(), candidate) for virtual in item.paths())
            work.append(item)
        except ImportIssue as error:
            issues.append(error)
        except OSError as error:
            issues.append(ImportIssue("asset.import.io", candidate, str(error)))
    return work, issues


def validate_recipes(root: Path, platform: str, source: str | None = None) -> list[dict]:
    """Validate selected recipes and their ownership without writing any files."""
    _, issues = _work(root.resolve(), platform, source)
    return [issue.diagnostic for issue in issues]


def expected_outputs(root: Path, platform: str) -> list[str]:
    """Return valid cooked virtual paths that a pre-Cooking dependency check can resolve."""
    work, issues = _work(root.resolve(), platform, None)
    if issues:
        raise issues[0]
    return sorted({path for item in work for path in item.paths()})


def _atomic_bytes(path: Path, data: bytes, scratch: Path | None = None) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    handle, name = tempfile.mkstemp(dir=scratch or path.parent, prefix=".ikigai-import-")
    temporary = Path(name)
    try:
        with os.fdopen(handle, "wb") as output:
            output.write(data)
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def _atomic_copy(source: Path, destination: Path, scratch: Path | None = None, checksum: str | None = None) -> None:
    destination.parent.mkdir(parents=True, exist_ok=True)
    handle, name = tempfile.mkstemp(dir=scratch or destination.parent, prefix=".ikigai-import-")
    temporary = Path(name)
    try:
        with os.fdopen(handle, "wb") as output, source.open("rb") as input_file:
            shutil.copyfileobj(input_file, output, length=1024 * 1024)
        if checksum is not None and _digest(temporary) != checksum:
            raise ValueError(f"Bytes changed while copying {source}")
        os.replace(temporary, destination)
    finally:
        temporary.unlink(missing_ok=True)


def _expected_descriptor(work: Work) -> dict:
    descriptor = {
        "Width": work.width,
        "Height": work.height,
        "Channels": 4,
        "StreamMips": list(work.paths())[1:],
    }
    if work.recipe.repeat:
        descriptor.update(WrapS="REPEAT", WrapT="REPEAT")
    return descriptor


def _file_hashes(work: Work, directory: Path) -> dict[str, str]:
    hashes = {}
    for virtual, expected_bytes in work.paths().items():
        path = directory / virtual[1:]
        if not path.is_file() or is_link(path) or not path.resolve().is_relative_to(directory.resolve()):
            raise ValueError(f"Missing cooked asset {virtual}")
        if expected_bytes is not None and path.stat().st_size != expected_bytes:
            raise ValueError(f"Incorrect RGBA8 byte count for {virtual}")
        hashes[virtual] = _digest(path)
    descriptor = json.loads((directory / work.recipe.output[1:]).read_text(encoding="utf-8"))
    if descriptor != _expected_descriptor(work):
        raise ValueError(f"Unexpected cooked texture metadata for {work.recipe.output}")
    return hashes


def _cook(work: Work, cache: Path) -> dict:
    from PIL import Image, __version__ as pillow_version
    from PIL import features

    if __package__:
        from .cook_texture import cook
    else:
        from cook_texture import cook

    source_hash = _digest(work.source.path)

    def check_inputs() -> None:
        if _digest(work.source.path) != source_hash:
            raise ImportIssue("asset.import.changed", work.source.virtual, "Source changed while Cooking")
        sidecar = work.sidecar.path if work.sidecar else work.source.path.with_name(work.source.path.name + RECIPE_SUFFIX)
        if (_digest(sidecar) if sidecar.is_file() else None) != work.sidecar_hash:
            raise ImportIssue("asset.import.changed", work.source.virtual, "Recipe changed while Cooking")

    settings = {
        "version": CACHE_VERSION,
        "recipe": replace(work.recipe, published={}).encode(),
        "owner": work.source.owner,
        "sourceHash": source_hash,
        "cookerHash": _digest(COOKER_SOURCE),
        "pillow": pillow_version,
        "zlib": features.version_codec("zlib"),
    }
    key = hashlib.sha256(_json_bytes(settings)).hexdigest()
    directory = cache / key / "files"
    metadata_path = directory.parent / "manifest.json"
    if any(is_link(path) for path in (directory.parent, directory, metadata_path)):
        raise ImportIssue("asset.import.cache", work.source.virtual, "Cache entry contains a link")
    cached = False
    try:
        stored = json.loads(metadata_path.read_text(encoding="utf-8"))
        hashes = _file_hashes(work, directory)
        cached = stored == {"settings": settings, "files": hashes}
    except (ValueError, OSError):
        pass
    if not cached:
        cache.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=".ikigai-cook-", dir=cache) as scratch_dir:
            scratch = Path(scratch_dir)
            snapshot = scratch / "source.png"
            shutil.copyfile(work.source.path, snapshot)
            if _digest(snapshot) != source_hash:
                raise ImportIssue("asset.import.changed", work.source.virtual, "Source changed while preparing Cooking")
            output_root = scratch / "files"
            try:
                cook(snapshot, output_root / work.recipe.output[1:], output_root, work.recipe.floor, work.recipe.repeat)
                hashes = _file_hashes(work, output_root)
            except (ValueError, OSError, SyntaxError, Image.DecompressionBombError) as error:
                raise ImportIssue("asset.import.cook", work.source.virtual, str(error)) from error
            check_inputs()
            # A key identifies deterministic bytes, so concurrent cooks can publish the same entry.
            for virtual, digest in hashes.items():
                target = directory / virtual[1:]
                if not target.resolve().is_relative_to(directory.resolve()) or any(
                    is_link(parent) for parent in target.parents if parent.is_relative_to(directory)
                ) or is_link(target):
                    raise ImportIssue("asset.import.cache", virtual, "Cooked destination contains a link")
                if not target.is_file() or _digest(target) != digest:
                    _atomic_copy(output_root / virtual[1:], target)
            _atomic_bytes(metadata_path, _json_bytes({"settings": settings, "files": hashes}))
    check_inputs()
    return {
        "source": work.source.virtual,
        "owner": work.source.owner,
        "key": key,
        "sourceHash": source_hash,
        "directory": str(directory),
        "files": hashes,
        "cached": cached,
        "published": work.recipe.published,
    }


@contextmanager
def _author_lock(root: Path, source: str):
    lock_path = root / "build" / "asset-import-locks" / hashlib.sha256(source.casefold().encode("utf-8")).hexdigest()
    lock_path.parent.mkdir(parents=True, exist_ok=True)
    with lock_path.open("a+b") as lock:
        if os.name == "nt":
            import msvcrt

            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_LOCK, 1)
        else:
            import fcntl

            fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def _publish_author_files(root: Path, work: Work, result: dict) -> None:
    directory = Path(result["directory"])
    owner = root / work.source.owner
    files = result["files"]
    published = work.recipe.published
    # Write the descriptor after the levels it references, then commit the recipe.
    ordered = [virtual for virtual in files if virtual != work.recipe.output] + [work.recipe.output]
    sidecar = owner / (work.source.virtual[1:] + RECIPE_SUFFIX)

    def check_inputs() -> None:
        current_recipe = _digest(sidecar) if sidecar.is_file() else None
        if is_link(sidecar) or current_recipe != work.sidecar_hash:
            raise ImportIssue("asset.import.changed", work.source.virtual, "Recipe changed during import")
        if is_link(work.source.path) or _digest(work.source.path) != result["sourceHash"]:
            raise ImportIssue("asset.import.changed", work.source.virtual, "Source changed during import")

    check_inputs()
    scratch = Path(tempfile.mkdtemp(prefix=".ikigai-import-rollback-", dir=root / "build"))
    rollback_failed = False
    try:
        saved = {}
        touched = []
        for index, virtual in enumerate(dict.fromkeys(ordered + sorted(published))):
            target = owner / virtual[1:]
            if is_link(target):
                raise ImportIssue("asset.import.output_conflict", virtual, "Output became a link")
            if target.exists():
                if published.get(virtual) != _digest(target):
                    raise ImportIssue("asset.import.output_conflict", virtual, "Output changed during import")
                backup = scratch / str(index)
                shutil.copyfile(target, backup)
                saved[target] = backup
        try:
            for virtual in ordered:
                if files[virtual] == published.get(virtual) and owner / virtual[1:] in saved:
                    continue
                target = owner / virtual[1:]
                _atomic_copy(directory / virtual[1:], target, scratch, files[virtual])
                touched.append(target)
            for virtual in sorted(published.keys() - files.keys()):
                target = owner / virtual[1:]
                if target in saved:
                    target.unlink()
                    touched.append(target)
            data = _json_bytes(replace(work.recipe, published=files).encode())
            check_inputs()
            if not sidecar.is_file() or sidecar.read_bytes() != data:
                _atomic_bytes(sidecar, data, scratch)
        except BaseException:
            try:
                for target in reversed(touched):
                    if target in saved:
                        _atomic_copy(saved[target], target, scratch)
                    else:
                        target.unlink(missing_ok=True)
            except OSError as error:
                rollback_failed = True
                backups = {str(target): str(backup) for target, backup in saved.items()}
                _atomic_bytes(scratch / "restore.json", _json_bytes(backups))
                raise OSError(f"Could not restore authored files. Backups are in {scratch}") from error
            raise
    finally:
        if not rollback_failed:
            shutil.rmtree(scratch)


def import_png(
    root: Path, platform: str, source: str, cache: Path, floor: int | None = None, repeat: bool | None = None,
) -> dict:
    """Import or reimport one PNG and publish editor-visible outputs beside it."""
    root, cache = root.resolve(), cache.resolve()
    _check_cache_root(root, cache)
    with _author_lock(root, source):
        entries = _catalog(root, platform)
        work = _prepare(entries, source, floor, repeat)
        _conflicts(work, entries)
        result = _cook(work, cache)
        _publish_author_files(root, work, result)
        result["published"] = result["files"]
        return result


def cook_all(root: Path, platform: str, cache: Path, source: str | None = None) -> list[dict]:
    """Cook saved PNG recipes into the build cache without writing author assets."""
    root, cache = root.resolve(), cache.resolve()
    _check_cache_root(root, cache)
    work, issues = _work(root, platform, source)
    if issues:
        raise issues[0]
    if source is not None and work[0].sidecar is None:
        raise ImportIssue("asset.import.recipe", source, "Import the PNG first to save its recipe")
    return [_cook(item, cache) for item in work]


def _check_cache_root(root: Path, cache: Path) -> None:
    if any(cache.is_relative_to((root / directory).resolve()) for directory in ("assets", "assets_packs")):
        raise ValueError("The cook cache must be outside the authored content directories")
