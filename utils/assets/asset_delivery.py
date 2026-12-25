"""Compile, stage and verify a delivery using the existing platform toolchains."""

from __future__ import annotations

from collections import Counter
from contextlib import contextmanager
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

if __package__:
    from . import content_packs
else:
    import content_packs


REPORT = "build-report.json"
OVERLAY_ENV = "IKIGAI_DELIVERY_OVERLAY"
DESKTOP = {"windows", "linux", "macos"}
APK = {"android", "quest"}
BACKEND_ORDER = ("opengl", "vulkan", "dx12", "metal")
BACKENDS = {
    "windows": {"opengl", "vulkan", "dx12"},
    "linux": {"opengl", "vulkan"},
    "macos": {"opengl", "vulkan", "metal"},
    "ios": {"opengl", "metal"},
    "web": {"opengl"},
    "android": {"opengl"},
    "quest": {"opengl", "vulkan"},
}


def _sha256(stream) -> str:
    digest = hashlib.sha256()
    while chunk := stream.read(1024 * 1024):
        digest.update(chunk)
    return digest.hexdigest()


def _file_hash(path: Path) -> str:
    with path.open("rb") as stream:
        return _sha256(stream)


def _relative(path: str) -> Path:
    if "\\" in path or ":" in path or any(part in {"", ".", ".."} for part in path.split("/")):
        raise ValueError(f"Invalid delivery path {path!r}")
    return Path(path)


def _vfs_relative(path: str) -> Path:
    if not path.startswith("/"):
        raise ValueError(f"Expected an absolute virtual path, got {path!r}")
    return _relative(path[1:])


def _write_json(path: Path, data) -> None:
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def _asset_roots(staged: Path, layout: str, packs: list[str]) -> dict[str, Path]:
    asset_root = staged / "assets" if layout == "repo" else staged
    pack_root = staged / ("assets_packs" if layout == "repo" else "packs")
    roots = {f"assets/{name}": asset_root / name for name in ("engine", "game")}
    roots.update({f"assets_packs/{name}": pack_root / name for name in packs})
    return roots


def _select_startup_backend(roots: dict[str, Path], backends: list[str]) -> None:
    # ResolveRenderBackend can infer a single compiled API but rejects ambiguous choices.
    if len(backends) < 2:
        return
    config = next((root / "Configs/render.json" for root in roots.values()
                   if (root / "Configs/render.json").is_file()), None)
    if not config:
        raise ValueError("Missing startup settings /Configs/render.json")
    settings = json.loads(config.read_text(encoding="utf-8"))
    if not isinstance(settings, dict) or "##parent" in settings:
        raise ValueError("Multi-backend delivery expects a standalone /Configs/render.json")
    available = ["DIRECTX12" if name == "dx12" else name.upper() for name in backends]
    if settings.get("backend") not in available:
        settings["backend"] = available[0]
        _write_json(config, settings)
        print(f"Startup graphics API in this delivery: {available[0]}", file=sys.stderr, flush=True)


def apply_cooked_overlay(staged: Path, layout: str, packs: list[str], delivery: dict) -> None:
    """Apply a checked cook snapshot inside the private staging tree."""
    roots = _asset_roots(staged, layout, packs)
    _select_startup_backend(roots, delivery["backends"])
    cooked = delivery["textures"]
    replaced = set()
    for result in cooked:
        owner = result["owner"]
        if owner not in roots:
            raise ValueError(f"Cooked output targets an excluded content root: {owner}")
        destination = roots[owner]
        source_path = result["source"]
        source = destination / _vfs_relative(source_path)
        if not source.is_file():
            raise ValueError(f"Cooked input is absent from staging: {source_path}")
        if result.get("sourceHash") and _file_hash(source) != result["sourceHash"]:
            raise ValueError(f"Source changed after cooking: {source_path}")
        cache = Path(result["directory"])
        cache_files = result["files"]
        previous_files = result.get("published", {})
        for vfs_path, expected in previous_files.items():
            if vfs_path in cache_files:
                continue
            old = destination / _vfs_relative(vfs_path)
            if old.exists():
                if _file_hash(old) != expected:
                    raise ValueError(f"Stale output has changed since import: {vfs_path}")
                old.unlink()
        for vfs_path, expected in cache_files.items():
            relative = _vfs_relative(vfs_path)
            target = destination / relative
            if relative.suffix not in {".texture", ".rgba8"}:
                raise ValueError(f"Unsupported cooked file: {vfs_path}")
            if vfs_path.casefold() in replaced:
                raise ValueError(f"Duplicate cooked output: {vfs_path}")
            replaced.add(vfs_path.casefold())
            if target.exists() and _file_hash(target) not in {previous_files.get(vfs_path), expected}:
                raise ValueError(f"Cooked output would replace an unrelated file: {vfs_path}")
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(cache / relative, target)
            if _file_hash(target) != expected:
                raise ValueError(f"Cooked file differs from its manifest: {vfs_path}")

    for directory in roots.values():
        for file in content_packs.asset_files(directory):
            if file.name.lower().endswith(".png.import.json") or (
                directory.parent.name in {"assets_packs", "packs"} and file == directory / "README.md"
            ):
                file.unlink()


def _index_content(staged: Path, layout: str, packs: list[str]) -> dict[str, Path]:
    content = {}
    names = {}
    for owner, directory in _asset_roots(staged, layout, packs).items():
        for file in content_packs.asset_files(directory):
            path = "/" + file.relative_to(directory).as_posix()
            if path == "/pack.json" or (path == "/README.md" and owner.startswith("assets_packs/")):
                continue
            key = path.casefold()
            if key in names and not (
                path == "/Configs/input.input" and owner == "assets/game" and names[key] == ("assets/engine", path)
            ):
                raise ValueError(f"Duplicate virtual path {path} in {names[key][0]} and {owner}")
            names[key] = (owner, path)
            content[path] = file
    return content


def _check_content(staged: Path, layout: str, packs: list[str], cooked: list[dict]) -> None:
    content = _index_content(staged, layout, packs)
    if "/scenes/scene.json" not in content:
        raise ValueError("The default scene /scenes/scene.json is absent from the delivery")
    for result in cooked:
        for path, expected in result["files"].items():
            if path not in content or _file_hash(content[path]) != expected:
                raise ValueError(f"Cooked output missing or damaged in staged content: {path}")
    for path, file in content.items():
        if not path.endswith(".texture"):
            continue
        descriptor = json.loads(file.read_text(encoding="utf-8"))
        if not isinstance(descriptor, dict):
            raise ValueError(f"Expected a texture descriptor object: {path}")
        mips = descriptor.get("StreamMips")
        if mips is None or mips == []:
            continue
        width = descriptor.get("Width")
        height = descriptor.get("Height")
        if (not isinstance(mips, list) or type(width) is not int or type(height) is not int
                or not 1 <= width <= 16384 or not 1 <= height <= 16384 or descriptor.get("Channels") != 4
                or len(mips) > max(width, height).bit_length()):
            raise ValueError(f"Invalid RGBA8 streaming descriptor: {path}")
        for mip in mips:
            if not isinstance(mip, str) or mip not in content:
                raise ValueError(f"Missing texture level {mip!r} referenced by {path}")
            if content[mip].stat().st_size != width * height * 4:
                raise ValueError(f"Invalid RGBA8 level size for {mip} referenced by {path}")
            width = max(1, width // 2)
            height = max(1, height // 2)


def _snapshot(directory: Path) -> list[dict]:
    return [
        {"path": file.relative_to(directory).as_posix(), "bytes": file.stat().st_size, "sha256": _file_hash(file)}
        for file in content_packs.asset_files(directory)
        if file.relative_to(directory).as_posix() not in {content_packs.STAGE_MARKER, REPORT}
    ]


def _check_snapshot(directory: Path, files: list[dict]) -> None:
    root = directory.resolve()
    recorded = set()
    for record in files:
        if (not isinstance(record, dict) or not isinstance(record.get("path"), str)
                or type(record.get("bytes")) is not int or not isinstance(record.get("sha256"), str)):
            raise ValueError("Invalid file entry in the delivery report")
        relpath = record["path"]
        if relpath.casefold() in recorded:
            raise ValueError(f"Duplicate report entry: {relpath}")
        recorded.add(relpath.casefold())
        file = directory / _relative(relpath)
        if (not file.is_file() or content_packs.is_link(file) or not file.resolve().is_relative_to(root)
                or file.stat().st_size != record["bytes"]
                or _file_hash(file) != record["sha256"]):
            raise ValueError(f"Missing or damaged file in delivery: {relpath}")
    for file in content_packs.asset_files(directory):
        relative = file.relative_to(directory).as_posix()
        if relative not in {REPORT, content_packs.STAGE_MARKER} and relative.casefold() not in recorded:
            raise ValueError(f"Unlisted file in delivery: {relative}")


def _check_apk(artifact: Path, expected: list[dict]) -> None:
    try:
        apk = zipfile.ZipFile(artifact)
    except zipfile.BadZipFile as error:
        raise ValueError(f"Invalid APK archive: {artifact}") from error
    with apk:
        asset_prefixes = ("assets/engine/", "assets/game/", "assets/packs/")
        assets = [entry.filename for entry in apk.infolist() if not entry.is_dir() and entry.filename.startswith(asset_prefixes)]
        duplicates = [name for name, count in Counter(assets).items() if count > 1]
        if duplicates:
            raise ValueError(f"Duplicate APK asset: {duplicates[0]}")
        unexpected = set(assets).difference("assets/" + record["path"] for record in expected)
        if unexpected:
            raise ValueError(f"Unexpected APK asset: {min(unexpected)}")
        for record in expected:
            name = "assets/" + record["path"]
            try:
                entry = apk.getinfo(name)
            except KeyError as error:
                raise ValueError(f"Missing APK asset: {name}") from error
            try:
                with apk.open(entry) as stream:
                    if entry.file_size != record["bytes"] or _sha256(stream) != record["sha256"]:
                        raise ValueError(f"Damaged APK asset: {name}")
            except zipfile.BadZipFile as error:
                raise ValueError(f"Damaged APK asset: {name}") from error


def _check_web(directory: Path, expected: list[dict]) -> None:
    # Emscripten's file packager emits an offset table for its preload archive.
    script = (directory / "IkigaiEngine.js").read_text(encoding="utf-8")
    marker = re.search(r'\bloadPackage\s*\(\s*(\{\s*(?:"files"|files)\s*:)', script)
    if not marker:
        raise ValueError("Cannot read the Emscripten preload offset table")
    # Release minification drops quotes from object keys. Keep string literals intact.
    tokens = re.compile(r'"(?:\\.|[^"\\])*"|(?P<key>files|filename|start|end|remote_package_size)(?=\s*:)')
    payload = tokens.sub(lambda match: json.dumps(match["key"]) if match["key"] else match[0], script[marker.start(1):])
    decoder = json.JSONDecoder()
    metadata, _ = decoder.raw_decode(payload)
    entries = metadata.get("files")
    if not isinstance(entries, list):
        raise ValueError("Invalid Emscripten preload archive index")
    files = {}
    for entry in entries:
        if (not isinstance(entry, dict) or not isinstance(entry.get("filename"), str)
                or type(entry.get("start")) is not int or type(entry.get("end")) is not int):
            raise ValueError("Invalid Emscripten preload archive entry")
        files[entry["filename"]] = entry
    data = directory / "IkigaiEngine.data"
    size = data.stat().st_size
    if len(files) != len(entries) or metadata.get("remote_package_size") != size:
        raise ValueError("Invalid Emscripten preload archive index")
    unexpected = files.keys() - {"/" + record["path"] for record in expected}
    if unexpected:
        raise ValueError(f"Unexpected Web preload asset: {min(unexpected)}")
    with data.open("rb") as stream:
        for record in expected:
            name = "/" + record["path"]
            entry = files.get(name)
            if not entry or not 0 <= entry["start"] <= entry["end"] <= size:
                raise ValueError(f"Missing Web preload asset: {name}")
            length = entry["end"] - entry["start"]
            stream.seek(entry["start"])
            if length != record["bytes"]:
                raise ValueError(f"Invalid Web preload asset size: {name}")
            digest = hashlib.sha256()
            while length:
                chunk = stream.read(min(length, 1024 * 1024))
                if not chunk:
                    raise ValueError(f"Truncated Web preload asset: {name}")
                digest.update(chunk)
                length -= len(chunk)
            if digest.hexdigest() != record["sha256"]:
                raise ValueError(f"Damaged Web preload asset: {name}")


@contextmanager
def _build_lock(directory: Path):
    directory.mkdir(parents=True, exist_ok=True)
    with (directory / ".delivery.lock").open("a+b") as lock:
        lock.seek(0)
        try:
            if os.name == "nt":
                import msvcrt

                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl

                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise ValueError(f"A build for this target is already running: {directory}") from error
        yield


def _build_command(root: Path, platform: str, config: str, backends: list[str], tree: Path, runtime: Path) -> list[str]:
    target = {"windows": "win", "macos": "mac"}.get(platform, platform)
    command = [
        sys.executable, "-u", str(root / "run_vs.py"), "-p", target,
        "--build", "-t", config, "-g", *backends,
        "-b", str(tree), "-o", str(runtime), "--no-log", "--skip-setup",
        "-DUSE_EDITOR=OFF", "-DUSE_FILE_WATCHER=OFF", "-DIKIGAI_BUILD_TEST_MODULE=OFF",
    ]
    if platform not in APK:
        command.extend(["--target", "IkigaiEngine"])
    if platform == "linux":
        command.extend(["-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON", "-DCMAKE_INSTALL_RPATH=$ORIGIN"])
    return command


def _copy_runtime(platform: str, runtime: Path, staged: Path) -> str:
    if platform == "macos":
        bundle = "IkigaiEngine.app"
        shutil.copytree(runtime / bundle, staged / bundle)
        executable = bundle + "/Contents/MacOS/IkigaiEngine"
    elif platform == "ios":
        bundle = "IkigaiEngine.app"
        # CMake's Xcode generator may append the SDK to the configuration path.
        bundles = [path / bundle for path in runtime.parent.glob(f"{runtime.name}*") if (path / bundle).is_dir()]
        if len(bundles) != 1:
            raise ValueError(f"Expected one signed iOS bundle for {runtime.name}, found {len(bundles)}")
        shutil.copytree(bundles[0], staged / bundle)
        return bundle
    elif platform == "web":
        executable = "IkigaiEngine.html"
        for extension in (".html", ".js", ".wasm", ".data"):
            name = "IkigaiEngine" + extension
            shutil.copy2(runtime / name, staged / name)
        return executable
    elif platform in APK:
        packages = sorted(runtime.glob("*.apk"))
        if not packages:
            raise ValueError(f"No APK was generated in {runtime}")
        for package in packages:
            shutil.copy2(package, staged / package.name)
        metadata = runtime / "output-metadata.json"
        if metadata.is_file():
            shutil.copy2(metadata, staged / metadata.name)
        return packages[0].name
    else:
        executable = "IkigaiEngine.exe" if platform == "windows" else "IkigaiEngine"
        shutil.copy2(runtime / executable, staged / executable)
    for file in runtime.iterdir():
        if file.is_file() and (file.suffix.lower() in {".dll", ".dylib"} or re.search(r"\.so(?:\.|$)", file.name)):
            shutil.copy2(file, staged / file.name)
    if platform == "windows" and runtime.name == "Debug":
        for file in runtime.glob("*.pdb"):
            shutil.copy2(file, staged / file.name)
    if not (staged / executable).is_file():
        raise ValueError(f"Build did not generate {executable}")
    return executable


def _check_embedded(platform: str, build_tree: Path, package: Path, packs: list[str], cooked: list[dict], validate_stage) -> None:
    if platform in APK:
        content = build_tree / "app" / "src" / "main" / "assets"
        _check_content(content, "apk", packs, cooked)
        files = _snapshot(content)
        for artifact in package.glob("*.apk"):
            _check_apk(artifact, files)
    elif platform == "web":
        content = build_tree / "cmake" / "web" / "content"
        _check_content(content, "repo", packs, cooked)
        if validate_stage is not None:
            validate_stage(content)
        _check_web(package, _snapshot(content))
    elif platform == "ios":
        content = package / "IkigaiEngine.app"
        _check_content(content, "repo", packs, cooked)
        if validate_stage is not None:
            validate_stage(content)


def _publish(staged: Path, destination: Path, previous: Path) -> None:
    try:
        if destination.exists():
            destination.rename(previous)
        staged.rename(destination)
    except BaseException:
        if previous.exists() and not destination.exists():
            previous.rename(destination)
        raise


def _build_metadata(root: Path, build_tree: Path) -> dict:
    metadata = {"python": sys.version.split()[0]}
    if git := shutil.which("git"):
        revision = subprocess.run(
            [git, "rev-parse", "HEAD"], cwd=root, capture_output=True, text=True, check=False
        )
        if revision.returncode == 0:
            metadata["revision"] = revision.stdout.strip()
    cache = build_tree / "CMakeCache.txt"
    if cache.is_file():
        values = dict(re.findall(r"^(CMAKE_(?:CACHE_[A-Z_]+_VERSION|GENERATOR)):[^=]+=(.*)$",
                                 cache.read_text(encoding="utf-8"), re.MULTILINE))
        parts = [values.get(f"CMAKE_CACHE_{name}_VERSION") for name in ("MAJOR", "MINOR", "PATCH")]
        if all(parts):
            metadata["cmake"] = ".".join(parts)
        if "CMAKE_GENERATOR" in values:
            metadata["generator"] = values["CMAKE_GENERATOR"]
    return metadata


def _launch(root: Path, output: Path, executable: str, platform: str, backends: list[str]) -> None:
    program = output / executable
    if platform == "web":
        emrun = root / "3rd" / "emsdk" / "upstream" / "emscripten" / "emrun.py"
        if not emrun.is_file():
            raise FileNotFoundError(f"Web launcher not found: {emrun}")
        command = [sys.executable, str(emrun), str(program)]
    else:
        command = [str(program), "--assets", str(output / "assets")]
        if len(backends) == 1:
            command.extend(["--render-backend", backends[0]])
    kwargs = {"creationflags": subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == "nt" else {
        "start_new_session": True
    }
    process = subprocess.Popen(
        command, cwd=output, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **kwargs
    )
    print(f"Started {program.name} (PID {process.pid})", file=sys.stderr, flush=True)


def build(
    root: Path, output: Path, platform: str, config: str, backends: list[str],
    cooked: list[dict], run: bool = False, *, validate_stage=None,
) -> dict:
    """Build in an isolated directory and publish only a verified package."""
    if (platform not in BACKENDS or config not in {"Debug", "Release"} or not backends
            or set(backends) - BACKENDS[platform] or len(backends) != len(set(backends))):
        raise ValueError("Invalid platform, configuration or graphics backends")
    if platform == "quest" and len(backends) != 1:
        raise ValueError("Quest needs one graphics backend per APK")
    host = {"win32": "windows", "linux": "linux", "darwin": "macos"}.get(sys.platform)
    if run and platform not in {host, "web"}:
        raise ValueError(f"Build & Run requires the native desktop host or Web. Build the {platform} package for device deployment.")
    root = root.resolve()
    output = output.absolute()
    if content_packs.is_link(output) or output.resolve() != output:
        raise ValueError(f"Delivery path must be a real directory: {output}")
    if not output.is_relative_to(root / "out" / "deliveries"):
        raise ValueError("Delivery output must be below out/deliveries")
    backends = [backend for backend in BACKEND_ORDER if backend in backends]
    key = "-".join(backends)
    workspace = root / "build" / "asset-delivery" / platform / config / key
    build_tree = workspace / "build"
    runtime = workspace / "runtime"
    packs = content_packs.select_packs(content_packs.read_packs(root), platform)
    with _build_lock(workspace):
        if output.exists() and (not output.is_dir() or not (output / REPORT).is_file()):
            raise ValueError(f"Refusing to replace a directory without a delivery report: {output}")
        output.parent.mkdir(parents=True, exist_ok=True)
        scratch = Path(tempfile.mkdtemp(prefix=".delivery-", dir=output.parent))
        previous = scratch / "previous"
        staged = scratch / "staged"
        published = False
        try:
            overlay = scratch / "overlay.json"
            delivery = {"textures": cooked, "backends": backends}
            _write_json(overlay, delivery)
            env = {**os.environ, OVERLAY_ENV: str(overlay), "PYTHONDONTWRITEBYTECODE": "1"}
            if Path(sys.prefix).resolve() == (root / ".venv").resolve():
                env["IKIGAI_PROJECT_PYTHON"] = "1"
            if platform not in APK:
                # Prevent run_vs.py from putting source-root junctions in the build and runtime trees.
                for directory in (build_tree, runtime / config):
                    (directory / "assets").mkdir(parents=True, exist_ok=True)
            # These platforms embed assets at link time and CMake only tracks C++ inputs.
            if platform == "web":
                (runtime / config / "IkigaiEngine.html").unlink(missing_ok=True)
            elif platform == "ios":
                for directory in runtime.glob(f"{config}*"):
                    (directory / "IkigaiEngine.app" / "IkigaiEngine").unlink(missing_ok=True)
            print(f"Building {platform} {config} ({', '.join(backends)})", file=sys.stderr, flush=True)
            subprocess.run(
                _build_command(root, platform, config, backends, build_tree, runtime),
                cwd=root, env=env, stdout=sys.stderr, stderr=subprocess.STDOUT, check=True,
            )
            if platform in DESKTOP:
                content_packs.stage(root, staged, platform, "repo", delivery=delivery)
                _check_content(staged, "repo", packs, cooked)
                if validate_stage is not None:
                    validate_stage(staged)
                (staged / content_packs.STAGE_MARKER).unlink()
            else:
                staged.mkdir()
            executable = _copy_runtime(platform, runtime / config, staged)
            if platform not in DESKTOP:
                _check_embedded(platform, build_tree, staged, packs, cooked, validate_stage)
            files = _snapshot(staged)
            report = {
                "version": 1,
                "platform": platform,
                "config": config,
                "backends": backends,
                "packs": packs,
                "executable": executable,
                "builtAt": datetime.now(timezone.utc).isoformat(),
                "tools": _build_metadata(root, build_tree),
                "cookedAssets": [
                    {"source": result["source"], "owner": result["owner"], "key": result.get("key")}
                    for result in cooked
                ],
                "files": files,
                "bytes": sum(record["bytes"] for record in files),
            }
            _write_json(staged / REPORT, report)
            verify(staged)
            _publish(staged, output, previous)
            published = True
        finally:
            if published or not previous.exists():
                try:
                    shutil.rmtree(scratch)
                except OSError as error:
                    print(f"Could not clean temporary delivery {scratch}: {error}", file=sys.stderr, flush=True)
        if run:
            _launch(root, output, executable, platform, backends)
    return {**report, "output": str(output), "report": str(output / REPORT)}


def verify(output: Path) -> dict:
    """Check packaged bytes against the saved delivery report."""
    report_path = output / REPORT
    report = json.loads(report_path.read_text(encoding="utf-8"))
    if not isinstance(report, dict) or report.get("version") != 1 or not report.get("files") or not isinstance(report["files"], list):
        raise ValueError(f"Unsupported delivery report: {report_path}")
    _check_snapshot(output, report["files"])
    return {**report, "output": str(output.resolve()), "report": str(report_path.resolve())}
