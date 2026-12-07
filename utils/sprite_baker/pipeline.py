"""Run Blender once and reuse its captured views for independent exports."""
from contextlib import ExitStack, contextmanager
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from PIL import Image

from .atlas import channels, packed_layout
from .exporters import export, write_json


CACHE = Path(__file__).resolve().parents[1] / ".pack" / "sprite_baker"


def cache_for(path):
    suffix = hashlib.sha256(os.fsencode(path.resolve())).hexdigest()[:10]
    return CACHE / f"{path.stem}-{suffix}"


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def blender_path(explicit):
    if explicit or os.environ.get("BLENDER"):
        return explicit or os.environ["BLENDER"]
    found = shutil.which("blender")
    if found:
        return found
    if sys.platform == "win32":
        folder = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Blender Foundation"
        installed = sorted(folder.glob("Blender */blender.exe"))
        if installed:
            return str(installed[-1])
    if sys.platform == "darwin":
        return "/Applications/Blender.app/Contents/MacOS/Blender"
    raise ValueError("Set BLENDER or pass --blender with the Blender executable path")


def run_blender(executable, command, request, result):
    worker = Path(__file__).with_name("blender_worker.py")
    args = [blender_path(executable), "--background", "--factory-startup", "--disable-autoexec",
            "--python-exit-code", "1", "--python", str(worker), "--", command, str(request), str(result)]
    # Keep Blender's extension cache local, and stdout machine-readable for inspect.
    env = dict(os.environ, BLENDER_USER_RESOURCES=str(CACHE / "blender"))
    subprocess.run(args, check=True, env=env, stdout=sys.stderr)
    return json.loads(result.read_text(encoding="utf-8"))


@contextmanager
def exclusive(directory):
    directory.mkdir(parents=True, exist_ok=True)
    lock = directory / ".sprite-baker.lock"
    try:
        lock.touch(exist_ok=False)
    except FileExistsError as exc:
        raise ValueError(f"Another bake may be running. Check {lock}") from exc
    try:
        yield
    finally:
        lock.unlink()


def owned_files(directory, manifest_name):
    path = directory / manifest_name
    if not path.exists():
        return {}
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("generator") != "sprite_baker" or not isinstance(data.get("files"), dict):
        raise ValueError(f"Unmanaged manifest: {path}")
    for name in data["files"]:
        if Path(name).name != name or name in ("", "..", manifest_name, ".sprite-baker.lock"):
            raise ValueError(f"Invalid output name in {path}: {name}")
    return data["files"]


@contextmanager
def publication(stage, directory, manifest_name, metadata):
    # Stage on the same volume. Validate ownership before replacing any published file.
    previous = owned_files(directory, manifest_name)
    files = {path.name: digest(path) for path in sorted(stage.iterdir())}
    write_json(stage / manifest_name, dict(metadata, generator="sprite_baker", files=files))
    changed = []
    for name in sorted(previous.keys() | files.keys()):
        target = directory / name
        if target.is_symlink():
            raise ValueError(f"Output is a symlink: {target}")
        if target.exists():
            current = digest(target)
            if current != previous.get(name):
                raise ValueError(f"Preserving existing or edited file: {target}. Choose a different output.")
            if current == files.get(name):
                continue
        changed.append(name)
    changed.append(manifest_name)
    backup = stage / "previous"
    backup.mkdir()
    installed = []
    try:
        for name in changed:
            target = directory / name
            if target.exists():
                target.replace(backup / name)
            if (stage / name).is_file():
                (stage / name).replace(target)
                installed.append(target)
        # Keep backups until all other formats have also been committed.
        yield
    except BaseException:
        for target in reversed(installed):
            target.unlink()
        for path in backup.iterdir():
            path.replace(directory / path.name)
        raise


def bake(recipe, cache, executable):
    with tempfile.TemporaryDirectory(dir=cache) as temporary:
        stage = Path(temporary)
        request = stage / "request.json"
        result = stage / "capture.json"
        write_json(request, recipe.capture)
        source = Path(recipe.capture["source"])
        source_hash = digest(source)
        manifest = run_blender(executable, "bake", request, result)
        if digest(source) != source_hash:
            raise ValueError("Source model changed during rendering. Run bake again.")
        request.unlink()
        result.unlink()
        visible = False
        for frame in manifest["frames"]:
            files = [frame[channel] for channel in channels(frame)]
            files.extend(frame.get("layers", {}).values())
            for filename in files:
                with Image.open(stage / filename) as image:
                    if image.mode != "RGBA" or list(image.size) != recipe.capture["resolution"]:
                        raise ValueError(f"Unexpected render format for {filename}")
                    if filename == frame["image"]:
                        if image.getchannel("A").getbbox():
                            visible = True
                        elif recipe.capture["mode"] == "directional_rig":
                            raise ValueError(f"Empty rig part {filename}. Check the rest pose and object visibility.")
        if not visible:
            raise ValueError("Every frame is fully transparent")
        manifest["sourceHash"] = source_hash
        with publication(stage, cache, "manifest.json", manifest):
            print(f"Captured {len(manifest['frames'])} images in {cache}")
    return manifest


def load_capture(recipe, cache):
    path = cache / "manifest.json"
    if not path.exists():
        raise ValueError(f"Run bake first. Missing {path}")
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("version") != 1 or data["capture"] != recipe.capture:
        raise ValueError("Capture settings changed. Run bake again.")
    source = Path(recipe.capture["source"])
    if source.exists() and digest(source) != data["sourceHash"]:
        raise ValueError("Source model changed. Run bake again.")
    for name, expected in owned_files(cache, "manifest.json").items():
        if digest(cache / name) != expected:
            raise ValueError(f"Move the edited cached frame {cache / name} aside and run bake again.")
    return data


def export_all(recipe, cache, manifest):
    filename = recipe.name + ".frames.json"
    packed = None
    if any(output.format == "ikigai" or (output.format == "spine" and not recipe.capture.get("layers"))
           for output in recipe.outputs):
        packed = packed_layout(manifest["frames"], cache, recipe)
    with ExitStack() as stack:
        pending = []
        for output in recipe.outputs:
            directory = output.directory
            stack.enter_context(exclusive(directory))
            stage = Path(stack.enter_context(tempfile.TemporaryDirectory(dir=directory)))
            metadata = export(recipe, output, manifest, cache, stage, packed)
            pending.append(publication(stage, directory, filename, metadata))
        for change in pending:
            stack.enter_context(change)
    for output in recipe.outputs:
        print(f"{output.format}: {output.directory / filename}")
