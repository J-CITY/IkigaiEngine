"""Asset and build commands shared by Build Manager and headless automation."""

from __future__ import annotations

import argparse
from contextlib import contextmanager, redirect_stdout
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

if __package__:
    from . import content_packs
else:
    import content_packs

ROOT = Path(__file__).resolve().parents[2]
BACKENDS = ("opengl", "vulkan", "dx12", "metal")
ENTRY_POINTS = ("/scenes/scene.json", "/Configs/render.json", "/Configs/input.input")


def arguments(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("validate", "import", "cook", "build", "run", "verify"),
                        help="run builds and launches, verify checks the last published delivery")
    parser.add_argument("--platform", required=True, choices=content_packs.PLATFORMS)
    parser.add_argument("--config", choices=("Debug", "Release"), default="Debug")
    parser.add_argument("--backends", nargs="+", choices=BACKENDS, default=["opengl"])
    parser.add_argument("--source", help="PNG virtual path. Limits validate/cook to this input.")
    parser.add_argument("--floor", type=int, help="Largest edge of the smallest mip")
    parser.add_argument("--repeat", action=argparse.BooleanOptionalAction, default=None)
    parser.add_argument("--json", action="store_true", help="Write a single JSON report to stdout")
    parser.add_argument("--strict", action="store_true", help="Check all optional assets as required dependencies")
    args = parser.parse_args(argv)
    if args.action == "import" and not args.source:
        parser.error("import requires --source /path/to/image.png")
    if args.source and args.action not in ("import", "validate", "cook"):
        parser.error("--source only applies to import, validate and cook")
    if args.action != "import" and (args.floor is not None or args.repeat is not None):
        parser.error("only import can change --floor and --repeat")
    args.backends = [name for name in BACKENDS if name in args.backends]
    return args


def write_json(path: Path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = tempfile.NamedTemporaryFile("w", dir=path.parent, encoding="utf-8", delete=False)
    try:
        with temporary as stream:
            json.dump(data, stream, ensure_ascii=False, indent=2)
            stream.write("\n")
        Path(temporary.name).replace(path)
    finally:
        Path(temporary.name).unlink(missing_ok=True)


@contextmanager
def exclusive(work: Path):
    """Advisory process lock. Closing the descriptor also releases it on a crash."""
    work.mkdir(parents=True, exist_ok=True)
    with (work / "pipeline.lock").open("a+b") as lock:
        lock.seek(0)
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise RuntimeError("Another asset pipeline command is active in this project") from error
        yield


def command(args, cwd=ROOT):
    result = subprocess.run(args, cwd=cwd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if result.returncode:
        raise RuntimeError((result.stdout + result.stderr).strip()[-5000:] or f"{args[0]} exited {result.returncode}")
    return result.stdout


def check_target(platform, backends):
    # Ask the same CMake code as run_vs.py, including the single-binding Quest constraint.
    target = {"windows": "win", "macos": "mac"}.get(platform, platform)
    flags = [f"-DUSE_{name.upper()}={'ON' if name in backends else 'OFF'}" for name in BACKENDS]
    command(["cmake", f"-DIKIGAI_PLATFORM={target}", *flags, "-P", ROOT / "cmake/ResolveBuildOptions.cmake"])


def validator(directory: Path):
    source = ROOT / "utils/tools/assetValidator"
    tool = directory / "tools/Release" / ("ikigai_asset_validator.exe" if os.name == "nt" else "ikigai_asset_validator")
    if not (directory / "CMakeCache.txt").is_file():
        print("Configuring the native asset validator...", flush=True)
        command(["cmake", "-S", source, "-B", directory, "-DCMAKE_BUILD_TYPE=Release"])
    print("Checking the native asset validator...", flush=True)
    command(["cmake", "--build", directory, "--config", "Release", "--target", "ikigai_asset_validator", "--parallel", "2"])
    if not tool.is_file():
        raise FileNotFoundError(f"Validator was not built at {tool}")
    return tool


def scan(tool, root, platform, strict, expected=()):
    args = [tool, "--root", root, "--platform", platform]
    for path in ENTRY_POINTS:
        args.extend(("--entry", path))
    with tempfile.TemporaryDirectory(dir=tool.parent) as directory:
        if expected:
            planned = Path(directory) / "expected.json"
            write_json(planned, expected)
            args.extend(("--expect-file", planned))
        result = subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if not result.stdout.strip():
        raise RuntimeError(result.stderr.strip() or f"Asset scanner exited {result.returncode}")
    data = json.loads(result.stdout)
    if result.returncode and not data["issues"]:
        raise RuntimeError(result.stderr.strip() or "Asset scanner failed without diagnostics")
    if strict:
        for issue in data["issues"]:
            if issue["code"] != "asset.dependency.duplicate":
                issue["severity"] = "error"
    return data


class Pipeline:
    def __init__(self, args, root):
        self.args = args
        self.root = root
        self.work = root / "build/asset-pipeline"
        self.target = Path(args.platform) / args.config / "-".join(args.backends)
        self.output = root / "out/deliveries" / self.target
        self.report = dict(version=1, action=args.action, platform=args.platform, config=args.config,
                           backends=args.backends, source=args.source, strict=args.strict, issues=[], success=False)
        self.phase = "target"

    def diagnose(self, issues):
        for issue in sorted(issues, key=lambda item: (item["path"], item["code"], item["message"])):
            issue = {**issue, "phase": self.phase}
            self.report["issues"].append(issue)
            print(f"[{issue['severity']}] {issue['code']} {issue['path']} {issue['message']}", flush=True)

    def failed(self):
        return any(item["severity"] == "error" for item in self.report["issues"])

    def execute(self):
        args = self.args
        print(f"{args.action} | {args.platform} | {args.config} | {', '.join(args.backends)}", flush=True)
        check_target(args.platform, args.backends)
        if __package__:
            from . import asset_delivery, asset_import
        else:
            import asset_delivery, asset_import

        if args.action == "verify":
            self.phase = "verify"
            self.report["delivery"] = asset_delivery.verify(self.output)
            print(f"Verified {self.output}")
            return

        cache = self.work / "cache"
        self.phase = "import"
        if args.action == "import":
            record = asset_import.import_png(self.root, args.platform, args.source, cache, args.floor, args.repeat)
            self.report["import"] = record
            print(f"Imported {record['source']} into {record['owner']} ({len(record['files'])} files)")
            return

        print("Checking image inputs and import recipes...", flush=True)
        self.diagnose(asset_import.validate_recipes(self.root, args.platform, args.source))
        if self.failed():
            return
        if not args.source:
            self.phase = "dependencies"
            packs = content_packs.select_packs(content_packs.read_packs(self.root), args.platform)
            self.report["packs"] = packs
            tool = validator(self.work / "validator")
            print(f"Scanning dependencies across {len(packs)} selected packs...", flush=True)
            data = scan(tool, self.root, args.platform, args.strict, asset_import.expected_outputs(self.root, args.platform))
            self.report["count"] = data["count"]
            self.diagnose(data["issues"])
            print(f"Scanned {data['count']} assets")
        if self.failed() or args.action == "validate":
            return

        self.phase = "cook"
        print("Cooking texture recipes...", flush=True)
        records = asset_import.cook_all(self.root, args.platform, cache, args.source)
        self.report["cooked"] = records
        print(f"Cooked {len(records)} textures, {sum(record['cached'] for record in records)} cache hits", flush=True)
        if not args.source:
            manifest = self.work / "manifests" / self.target / "textures.json"
            write_json(manifest, dict(version=1, textures=records))
            print(f"Manifest: {manifest}", flush=True)
        if args.action == "cook":
            return

        def validate_stage(staged):
            self.phase = "staging"
            data = scan(tool, staged, args.platform, args.strict)
            self.report["stagedCount"] = data["count"]
            self.diagnose(data["issues"])
            if self.failed():
                raise ValueError("The staged content failed validation")
            self.phase = "build"

        self.phase = "build"
        self.report["delivery"] = asset_delivery.build(
            self.root, self.output, args.platform, args.config, args.backends, records,
            run=args.action == "run", validate_stage=validate_stage)
        print(f"Delivery: {self.output}")

    def run(self):
        started = time.monotonic()
        now = datetime.now(timezone.utc)
        path = self.work / "reports" / f"{now:%Y%m%dT%H%M%S%fZ}-{os.getpid()}-{self.args.action}.json"
        self.report.update(started=now.isoformat(), report=str(path))
        try:
            with exclusive(self.work):
                self.execute()
        except (OSError, ValueError, RuntimeError, ImportError, subprocess.SubprocessError) as error:
            fallback = dict(code=f"asset.{self.phase}.failed", severity="error",
                            path=self.args.source or "/", message=str(error))
            self.diagnose([getattr(error, "diagnostic", fallback)])
        self.report.update(success=not self.failed(), elapsedSeconds=round(time.monotonic() - started, 3))
        try:
            write_json(path, self.report)
            print(f"Report: {path}")
        except OSError as error:
            self.phase = "report"
            self.diagnose([dict(code="asset.report.failed", severity="error", path=str(path), message=str(error))])
            self.report["success"] = False
        print("Completed" if self.report["success"] else "Failed", flush=True)
        return self.report


def main(argv=None):
    args = arguments(argv)
    with redirect_stdout(sys.stderr if args.json else sys.stdout):
        report = Pipeline(args, ROOT).run()
    if args.json:
        print(json.dumps(report, ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
