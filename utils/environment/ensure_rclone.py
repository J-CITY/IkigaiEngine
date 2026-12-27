"""Find rclone on PATH or install the pinned standalone executable in the project cache."""

import hashlib
import os
from pathlib import Path
import platform
import shutil
import tempfile
import zipfile

from utils.environment.http_download import download_file


VERSION = "v1.76.1"
# https://downloads.rclone.org/v1.76.1/SHA256SUMS
ARCHIVE_SHA256 = {
    "windows-amd64": "dd427474e0cdb8bf1461c742340c893f153ec7bede92e5c1c80659248ec1dfa8",
    "windows-arm64": "66b5f01604aa913284689a6b0c1111523c4d8317d47650232cf995a9fe50f805",
    "linux-amd64": "76e009a1d5d9325eeec3f9e0f6140c48f7b06a8cc66cec4d8ce8f1024ffa6c31",
    "linux-arm64": "3eef4b7ed3f71f9d8c37ab63939caafb35f61441819bb91c53b4ce5c1181c698",
    "osx-amd64": "e87e6578a46f1f4fc6c47f06cc998b738c6ef4499ead8409f1a85fef63386213",
    "osx-arm64": "f8a11796fca19cf93e8f2ea9975c63ce976b48975af3f3ccf734441479eac292",
}


def ensure_rclone(cache, *, install=True):
    existing = shutil.which("rclone")
    if existing:
        return existing

    system = platform.system().lower()
    machine = platform.machine().lower()
    arch = {"x86_64": "amd64", "aarch64": "arm64"}.get(machine, machine)
    target = f"{'osx' if system == 'darwin' else system}-{arch}"
    if target not in ARCHIVE_SHA256:
        raise RuntimeError(f"No bundled rclone for {target}. Install rclone on PATH.")

    package = f"rclone-{VERSION}-{target}"
    name = "rclone.exe" if system == "windows" else "rclone"
    directory = Path(cache) / "rclone" / package
    executable = directory / name
    if executable.is_file() and executable.stat().st_size and os.access(executable, os.X_OK):
        return str(executable)
    if not install:
        raise RuntimeError("Dry run needs rclone. Run utils/assets/sync_assets.py config first.")

    directory.mkdir(parents=True, exist_ok=True)
    url = f"https://downloads.rclone.org/{VERSION}/{package}.zip"
    print(f"Installing {package} in {directory}", flush=True)
    with tempfile.TemporaryDirectory(dir=directory) as work:
        archive = Path(work) / "download.zip"
        download_file(url, str(archive))
        with archive.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != ARCHIVE_SHA256[target]:
                raise RuntimeError(f"SHA-256 mismatch for {package}.zip")
        # Only extract the expected executable and never expose a partial download.
        staged = Path(work) / name
        with zipfile.ZipFile(archive) as bundle:
            with bundle.open(f"{package}/{name}") as source, staged.open("xb") as dest:
                shutil.copyfileobj(source, dest)
        staged.chmod(0o755)
        staged.replace(executable)
    return str(executable)
