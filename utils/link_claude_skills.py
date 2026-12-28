"""Expose the project's shared skills to Claude Code through local links."""

import os
from pathlib import Path
import stat
import subprocess
import sys


def is_link(path: Path) -> bool:
    if path.is_symlink():
        return True
    return os.name == "nt" and path.lstat().st_reparse_tag == stat.IO_REPARSE_TAG_MOUNT_POINT


def create_link(source: Path, target: Path) -> None:
    if os.name != "nt":
        target.symlink_to(os.path.relpath(source, target.parent), target_is_directory=True)
        return

    # Delayed expansion keeps spaces and command metacharacters in paths literal.
    result = subprocess.run(
        'cmd.exe /d /v:on /c mklink /J "!IKIGAI_LINK!" "!IKIGAI_SOURCE!"',
        env=dict(os.environ, IKIGAI_LINK=str(target), IKIGAI_SOURCE=str(source)),
        stdout=subprocess.DEVNULL,
    )
    if result.returncode:
        raise OSError(f"Cannot create junction {target}")


def link_skills(root: Path) -> None:
    skills = sorted(
        path for path in (root / ".agents" / "skills").glob("*/SKILL.md") if path.is_file()
    )
    if not skills:
        raise OSError("No shared skills found. Run git submodule update --init -- .agents")

    destination = root / ".claude" / "skills"
    for directory in (destination.parent, destination):
        if os.path.lexists(directory) and (is_link(directory) or not directory.is_dir()):
            raise OSError(f"Expected a local directory at {directory}")

    missing = []
    for skill in skills:
        source = skill.parent
        target = destination / source.name
        if not os.path.lexists(target):
            missing.append((source, target))
        elif not is_link(target) or not target.is_dir() or not target.samefile(source):
            raise OSError(f"Refusing to replace existing path {target}")

    destination.mkdir(parents=True, exist_ok=True)
    for source, target in missing:
        create_link(source, target)
    print(f"Claude Code skills: {len(skills)} linked, {len(missing)} created.")


if __name__ == "__main__":
    try:
        link_skills(Path(__file__).resolve().parents[1])
    except OSError as error:
        sys.exit(str(error))
