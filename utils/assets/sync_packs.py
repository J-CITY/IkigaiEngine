"""Bootstrap optional content at the revision pinned by the engine."""

from pathlib import Path
import subprocess
import sys


def prepare_packs(args):
    root = Path(__file__).resolve().parents[2]
    script = root / "assets_packs" / "tools" / "sync.py"
    if not args or args in (["--help"], ["-h"]):
        print("sync_packs.py init                         Check out the pinned assets_packs submodule")
        print("sync_packs.py pack|install|status|verify [PACK ... | --all] [--cache PATH]")
        print("sync_packs.py push (PACK ... | --all) [--cache PATH] [--dry-run]")
        print("Push uses only ZIPs matching binaries.lock.json. Use --dry-run to verify them offline.")
        return
    if args == ["init"] or (args and args[0] == "install" and not script.exists()):
        subprocess.run(["git", "submodule", "update", "--init", "--checkout", "--", "assets_packs"],
                       cwd=root, check=True)
    if args == ["init"]:
        return
    if not script.is_file():
        raise SystemExit("Run sync_packs.py init to check out assets_packs first.")
    subprocess.run([sys.executable, "-B", str(script), *args], check=True)


if __name__ == "__main__":
    try:
        prepare_packs(sys.argv[1:])
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)
