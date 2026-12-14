# IkigaiEngine-Assets

Optional content for [IkigaiEngine](https://github.com/J-CITY/IkigaiEngine).
Check this repository out at `assets_packs/` using the engine's pinned submodule.
Run these commands from the engine root with `run.cmd` on Windows or `sh run.sh` on Unix.

```bat
run.cmd utils/assets/sync_packs.py init
run.cmd utils/assets/sync_packs.py status
run.cmd utils/assets/sync_packs.py install demo_sponza
run.cmd utils/assets/sync_packs.py install --all
run.cmd utils/assets/sync_packs.py verify --all
```

Each directory with a `pack.json` contributes virtual paths at the engine's root.
The submodule contains descriptors, scenes, materials, shaders and scripts.
`tools/sync.py` uses the engine's Python utilities to manage binary payloads.
The manifest records archive and file SHA-256 hashes. Entries marked `local`
need a matching ZIP in the cache until an author publishes them to Drive.
Use `--cache PATH` to share an offline archive directory.

Authors can run `pack --all` to build ZIPs and `push --all` to build and upload
them using the engine's rclone configuration. A list of pack IDs also works.
Keep the Drive files readable by link and retain previous versions for old
engine revisions. Commit `binaries.lock.json` after publication, push this
repository, then update the submodule pointer in the engine.
