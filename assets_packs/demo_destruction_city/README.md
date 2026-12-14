# Destruction City

Open **Menu → Scenes → Destruction City** in the desktop editor with 3D physics. Alternatively pass `--scene=scenes/destruction-city.json` to the engine. The original cottage remains available under **Destruction Playground**.

The street has three destructible buildings with 792 sections, four parked cars and a tiled road. All four exterior walls, panes, partitions, floor slabs, roofs and rooftop equipment can break away. Foundations, scenery buildings and pavement furniture remain static. Road collision approximates each deformed tile with boxes.

Use LMB for one hit or hold it for repeated **Bullet** hits. **Impact** makes a broader dent and **Rocket** affects nearby surfaces. Each mode remembers its own strength. Hold RMB to look around with WASD, Q/E and Shift. Pause or slow the simulation to inspect fragments. **Focus last hit** centers the last contact. **Reset target** restores the whole affected building, a whole car with its glass or the entire continuous road surface. **Reset all** restores every target.

## Vehicles and road

Select **Car** and **Impact**. A **Light** hit dents a door. Three such hits on the same panel tear it off. A **Heavy** hit releases a wheel or panel immediately. A detached part can be hit again. **Reset target** on the part also restores the car it came from.

Each parked car has four wheel assemblies, eleven panels and six glass panes. The underframe stays in place. The two doors, front fenders, rear quarters, bumpers, hood, trunk and roof keep their mesh dents after release. Picking uses the current rendered triangles. The simulation uses boxes for panels and spheres for rolling wheels. These simplified shapes can leave small gaps around curved surfaces.

Tune [vehicles.json](destructibles/city/vehicles.json) and reopen the scene. `WheelThreshold` and `PanelThreshold` define accumulated damage before release. Direct **Impact** adds the normalized strength. `BulletScale` and `AreaScale` multiply it for the other modes. Area hits also fall off with distance to each part. `ReleaseSpeed` controls the launch velocity. The generator names each part under its car's prefix. The scene resolves these groups once on load.

For a large crater, use **Rocket** on a lane marking. The exposed gravel follows the depth of the deformed surface across the paint and adjoining tiles. Resetting the road restores the original mesh, markings and collision together.

## Building support

Each building in [supports.json](destructibles/city/buildings/supports.json) has its own support graph. Each member lists the sections it rests on and the minimum number that must survive. An empty support list marks a connection to the foundation. Names, cycles, duplicate members and cross-building links are checked on load. A missing ground-floor bay can release a slab, the walls above it and part of the roof. The other side of the building has its own load path. The model uses authored support thresholds without solving structural stresses.

## Fragment detail and performance

Masonry uses a gravel albedo and normal map on exposed faces. In each [building definition](destructibles/city/buildings/brick-shop.json), `InteriorUvScale` sets texture repeats per metre and `InteriorRelief` sets the displacement scale in metres (0–0.25, default 0). Masonry uses 0.085 m. Set it to zero for planar cuts. Glass and metal retain their own cut materials and straight edges.

An intact slab keeps its straight edges when it falls. When a piece splits, the fracture worker subdivides the cut surface and its boundary, adding up to 96 render triangles per piece. Both materials share the displaced edge positions, with smaller offsets on thin triangles. The extra triangles count toward the upload and cache budgets. Collision shapes and later cuts use the original surface, so small visible gaps may still block contact.

Use Windows Release for timing. From the repository root, with the editor enabled, run

```powershell
cmake --build build/windows --config Release --target IkigaiEngine --parallel 6
./out/windows/Release/IkigaiEngine.exe --scene=scenes/destruction-city.json --render-backend=opengl --render-executor=immediate --width=1100 --height=720 --windowed
```

Try **Wall**, **Rocket**, **Heavy** on a ground-floor pier. Aim at a loose piece with **Impact** for another cut. The widget shows the active profile, total depth limit and automatic levels. Hover over **Cached** (prepared cuts) and **Used** (cache hits) for memory and fallback counts.

Edit [structure.json](destructibles/city/structure.json) and reopen the scene. Set `Profile` to `Desktop`, `Mobile` or `Quest` to preview that preset. `Auto` selects Quest on Oculus/XR Android builds, Mobile on other Android, iOS and Web builds, and Desktop elsewhere. This content pack ships on desktop only. Choosing a preset on a desktop simulates its limits, not the device's performance.

| Profile | Total depth | Automatic levels | Distance | Debris threshold | Manual reserve | Cache depth / MiB | CPU / GPU burst slots per effect |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Desktop | 4 | 3 | 50 m | 130 | 16 | 2 / 24 | 6 / 4 |
| Mobile | 2 | 1 | 15 m | 16 | 3 | 1 / 6 | 2 / 0 |
| Quest | 2 | 1 | 20 m | 24 | 4 | 1 / 10 | 3 / 1 |

| Setting | Meaning |
| --- | --- |
| `MaximumDepth` | Total cut depth per piece, including initial damage (0–12). Individual asset limits also apply. |
| `AutomaticLevels` / `AutomaticDistance` | Extra generations after detachment and maximum camera distance in metres. Automatic cuts require a visible piece in the camera frustum. Set levels to zero to use direct hits only. |
| `MaximumPerFrame` / `MaxInFlight` | Secondary cuts submitted per editor frame (0–8) and outstanding requests (0–16). Zero submissions disables secondary cuts. |
| `MinimumVolume` / `AutomaticVolume` | Minimum parent volume in cubic metres for direct hits and automatic splits respectively. |
| `MaximumDebris` | Stop submitting secondary cuts at this number of temporary pieces and pending splits. Primary destruction, loss of support and multi-piece splits can still add bodies. |
| `ManualReserve` | Stop automatic cuts this many slots early. Desktop pauses automatic work at 114 and still accepts direct hits up to 130. A reserve at or above the threshold disables automatic splits. |
| `PrefractureDepth` / `PrefractureMemoryMiB` | Number of cached levels (0–4) and estimated resident geometry budget (up to 256 MiB). Set depth to zero to compare runtime slicing. |
| `ParticlePoolSize` / `GlintPoolSize` | Active burst slots for flying chips, glass and flash (0–6 each) and glass glints (0–4). Zero disables the corresponding layer. |
| `DustPoolSize` / `RubblePoolSize` | Simultaneous dust clouds (0–12) and street-level stone scatters (0–16). Desktop uses 12 and 16, Mobile 3 and 3, Quest 4 and 5. |
| `LandingSpeed` | Minimum closing speed in m/s for a landing effect on horizontal static geometry. Only the first qualifying contact of a masonry piece emits a burst. |
| `StabilizeDebris` | Solve independent contacts with stationary scenery per body. Dampen residual motion after sustained support. Sleeping pieces stay dynamic and wake on impact or loss of support. |
| `StrengthDefaults` | Initial strength for each mode from 0 to 1. The widget displays percentages. |
| `DebrisSelfCollision` | Disabled in this scene. Loose pieces can overlap one another. They still collide with scenery and receive hits. The profile reserves layer bit 29 for debris and bit 30 for surface proxies. |

Intact panels share a GPU model until a cut produces unique geometry. The city pipeline enables `BatchOpaque` on geometry and directional shadows, and `SingleDirectionalCascade` on the sun. These options default to false elsewhere. The single cascade trades near shadow detail for fewer draws. Turn it off and restart to compare all four cascades.

The top-level `MaximumContacts` in `structure.json` raises this world's contact ceiling to 12,288 during the demo. A collapsing floor can touch many pieces of scenery at once. The contact buffer grows on demand. `MaximumDebris` limits secondary cuts, so the number of bodies after loss of support can exceed that threshold.

The generator omits 15 unused post-processing passes and their render targets from the city pipeline. Geometry and composition keep their native resolution. Screen-space reflections, indirect lighting, contact shadows and bloom run at a third of each dimension. This can soften highlights and thin contact shadows. The source environment pipeline stays unchanged.

The scene prepares two layouts of angled cuts per shared definition on a background worker. The cache contains meshes, collision shapes and upload data for automatic splits. It lives in memory for this scene. Early requests, modified geometry and deeper levels use runtime slicing. Direct hits on loose pieces bias the cut toward the point of contact. Each successful split still creates physical bodies and uploads geometry.

The city sets `PhysicsSubsteps` to 1 per fixed tick. Set it to 2 to improve contact resolution for thin fast-moving pieces, or 0 to inherit the world setting. Detached glass expires after six simulation seconds. Large masonry fragments last 38 seconds. If a strong impact would leave invalid intersecting geometry even after retrying the cut, the section releases with its last valid mesh.

Each masonry burst uses 64 flying chips and 14 larger fragments. Street-level impacts scatter 52 small and 17 larger stones for 8–15 seconds, with a brief hop above the contact plane. These visual fragments use CPU particles and GPU instancing. They can cross kerbs or overlap because they have no individual collisions. Glass glints use the engine's GPU burst component with 256 particles per burst.

## Desktop content

The desktop pack contains the prepared road, pavement, building shells, window atlas, vehicle panels, convex glass, support layout and scene. The runtime mounts it at the virtual root. The damage profile is in `destructibles/city/structure.json`.

## Credits

- [Poly Haven](https://polyhaven.com/license) provides [Brick Wall 09](https://polyhaven.com/a/brick_wall_09), [Concrete](https://polyhaven.com/a/concrete), [Asphalt 01](https://polyhaven.com/a/asphalt_01), [Gravel Ground 01](https://polyhaven.com/a/gravel_ground_01) and [Wide Street 01](https://polyhaven.com/a/wide_street_01) under CC0.
- The R32 model by JiggleSticks is licensed under CC BY 4.0. The [model notice](models/city/cars/LICENSE.txt) lists the source, attribution and modifications. Strada comes from the existing project vehicle assets.
