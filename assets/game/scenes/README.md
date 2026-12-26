# Demo scenes

In the editor, open **Menu → Scenes** to select a demo. Physics entries are disabled when their build module is off. Reload a scene to reset its simulation; collapse the physics debug window to see the rendered objects underneath.

Click a mesh, a terrain surface or an object marker to select it and show its gizmo. Lights, cameras and particle emitters have distinct markers. Toggle them from **Window → Object Markers**. Enable **Window → Scene Editing** to drag a surface parallel to the screen or edit screen-space widgets. The Move and Rotate gizmos have World and Local axes. Scale follows the object's local axes. Esc cancels the current drag. Use Ctrl+Z to undo and Ctrl+Y or Ctrl+Shift+Z to redo. In the 3D Physics and Ragdoll demos, grabbing a body also selects it and shows the gizmo. Drag the body for physics or drag a gizmo handle to edit its pose. Widget Playground opens with the editor panels hidden. Use Window → Editor Panels to show them.

Run from the repository root (or beside the executable with its content links):

```powershell
.\out\windows\Debug\IkigaiEngine.exe --scene scenes/gui-demo.json
```

| Scene | Demonstration |
| --- | --- |
| `scenes/relay-09.json` | [Relay 09](../../../assets_packs/demo_relay/README.md) is a desktop first-person arena. Press F5, then click to practise against four bots. With the cursor free, press 2 to host or 3 to join a LAN match. |
| `scenes/rocket-lander.json` | Rocket Lander (Lua). Hold A and D together to lift off. Pulse A to tilt right or D to tilt left. Level the rocket and slow its descent onto the green deck. Each active engine burns fuel. A hard impact, leaving the screen or an empty tank starts a fresh round. |
| `scenes/ragdoll-demo.json` | Skinned mannequin with articulated rigid bodies. Hold LMB on a limb to lift it, then release to drop it. |
| `scenes/environment-demo.json` | The opening camera frames the exposed platform and the shelter under the same rain. Compare the surface underneath the roof with the open area, then adjust precipitation and wind in **Environment**. |
| `scenes/physics-3d-demo.json` | Pick up a box or ball with LMB. Drag from a corner to rotate the body and release to drop it. |
| `scenes/destruction-playground.json` | Click or hold LMB on the cottage to chip the masonry and eject debris. After a hole opens, aim at its edge to dislodge the damaged wall and bring down the roof above it. **Reset cottage** restores the building. |
| `scenes/destruction-city.json` | Desktop editor with 3D physics. Select **Bullet**, **Impact** or **Rocket**, adjust **Strength** and click the street, a car, a wall or a floor slab. Hold RMB and use WASD + Q/E to inspect the damage. **Reset target** restores a car, the road or the affected building. See the [city pack](../../../assets_packs/demo_destruction_city/README.md) for setup. |
| `scenes/layered-materials.json` | Switch between painted steel, bare steel and the mask. Adjust Wear and move the light to compare the surfaces. |
| `scenes/weathered-car.json` | Open **Cheats → Car layers** to toggle Rust, Dust and Wetness on the Strada's paint and adjust each strength from 0 to 1. Wetness tints the layers below and reduces their roughness. |
| `scenes/facial-expressions.json` | A stylized ceramic face with Joy, Sadness and Surprise presets and five independently editable morph targets. |
| `scenes/directional-sprite.json` | **Directional Sprite** uses the desktop pack `demo_directional_sprite` and IkigaiScript. Hold LMB to walk in place, release to idle, scroll to orbit and drag RMB to move the point light. Toggle Blend views to compare adjacent angle blending with nearest-view selection. The panel also offers PBR, Diffuse, map previews and material overrides. |
| `scenes/spineboy-mixer.json` | **Spineboy - Animation Mixer** (desktop, IkigaiScript). Select idle, walk, run or jump in the scene GUI. Drag **Mix duration** to set the next transition (0–1 s, initially 0.35 s). Esoteric Software supplies the artwork for noncommercial use. [Original Spineboy export](https://github.com/EsotericSoftware/spine-runtimes/tree/5cb78e77d3711ddcd80c7bd043bb11cf70fcc88c/examples/spineboy/export) · [Artwork license](../../../assets_packs/demo_spineboy/spine/spineboy/license.txt). |
| `scenes/spineboy-graph.json` | **Spineboy - State Graph** (desktop). Open `/spine/spineboy/spineboy.spinegraph` in File Browser, select Spineboy in the scene, and toggle `Moving` in the editor preview to switch between idle and run. The graph asset and scene live in `assets_packs/demo_spineboy/`. |
| `scenes/layered-spine.json` | **Layered Spine** plays a five-slot robot from the desktop pack `demo_directional_sprite`. Choose idle or walk, step through eight views, pause, and toggle individual slots. Use Hide all and enable one slot to inspect it in isolation. |
| `scenes/directional-rig.json` | **Directional Rig** previews a Spine skeleton from `demo_directional_sprite`. Step through eight skin and pose pairs, rotate a bone and toggle individual parts. |
| `scenes/directional-spine.json` | In **Directional Spine → Studio → Model**, choose the robot, roadster, drone, spider or dragon. **Ensemble** plays all five together. Use **Focus** to isolate one, **F8** for a clean gallery view and **Cheats → Spine** for bones and active atlas regions. The robot also has **Turntable**, **Follow cursor** and **Breakdown**. |
| `scenes/physics-2d-demo.json` | Visible 2D rigid bodies viewed with an orthographic camera. |
| `scenes/physics2d-cloth-wind.json` | Adjust signed wind speed and watch the free edge of the pinned cloth in the physics preview. The scene uses an 11×13 simulation grid and a lightweight GUI render graph. |
| `scenes/physics3d-cloth.json` | Change wind speed to push the suspended cloth against the sphere or pull it clear. This wind demo keeps rigid-body contacts and turns off cloth self-collision and the fluid barrier. |
| `scenes/physics3d-soft.json` | Reset the simulation to drop a deformable blue cube and an amber rigid cube onto the same floor. |
| `scenes/gui-widgets.json` | Widget Playground (800×600). Toggle the checkbox, type in the field, pick a combo option, drag the slider and scroll list, and hold the confirmation button to fill its progress bar. |
| `scenes/voxel-coast.json` | A seeded block coastline with five materials. Hold RMB and use WASD to fly, Q/E for height, Shift to accelerate. |
| `scenes/gui-demo.json` | SDF text, outlines/shadows, Bézier curves, gradients and hierarchical clipping. Use at least 800×600. |
| `scenes/particles-demo.json` | World-space billboard and mesh particles, screen-space particles and legacy emitter compatibility. |
| `scenes/particle-events-demo.json` | Firework launches and mesh fragments trigger secondary particles. **Secondary particles** controls event spawns. Replay uses the same seed for comparison. |
| `scenes/vfx-demo.json` | Desktop VFX gallery with flame, smoke, a repeating explosion and lightning. See the [effect breakdown](../../../assets_packs/demo_vfx/README.md) to reuse or tune each emitter. |
| `scenes/screen-probe-room.json` | Lumen-style screen-probe GI. Compare the contribution with **Indirect lighting** and move the point light between the terracotta and teal walls. Watch the color bounce on the plaster blocks and floor. Requires compute and half-float textures. |
| `scenes/virtual-geometry-gallery.json` | Nanite-style cluster LOD. Switch between Material, Cluster, LOD level and Group colors. Compare the visible triangle count using the camera presets and the pixel-error slider. Cluster rendering uses Vulkan or DirectX 12. Other backends draw the cooked fallback meshes. |
| `scenes/fur-rabbit.json` | Rotate the rabbit and compare the bare mesh with layered fur. Adjust **Fur length**, **Density** and **Shells** to see how they change coverage and the silhouette. |

The GI room, geometry gallery and rabbit ship in the desktop rendering demo pack. The GI room uses the existing `hybrid-sp` screen-space preset. The indirect-lighting control changes the probe contribution in composition while the probe history continues to update.

The physics demos require the corresponding build modules. Ragdoll requires 3D physics. Enable both for the full set:

```powershell
cmake -S . -B build/windows -DUSE_PHYSICS_2D=ON -DUSE_PHYSICS_3D=ON
cmake --build build/windows --config Debug --target IkigaiEngine --parallel 6
```

These commands update an already configured Windows build. The demos use ordinary scene components and do not require `testModule`.

The environment camera uses RMB + WASD, Q/E for height, Shift for faster movement. The Environment panel opens automatically for this scene and is also available from Window > Environment. It edits weather, sun azimuth, time of day, clouds, wind and quality live without selecting an object; Save scene persists all scene changes. The landscape uses the existing tiled SurfaceComponent (80 × 80 m, terrain LOD), with up to 16,000 grass tufts batched by tile and LOD rather than separate scene objects. Grass follows the sampled terrain and fades beyond 63–75 m; the pond basin excludes grass below the waterline. The pond uses the existing transparent surface-water material, not a fluid simulation. Only the central platform and shelter provide rigid-body collision; the generated hills have no physics heightfield collider. Its dedicated render graph retains shadow maps but disables screen-space contact shadows, which produced self-shadow stripes on the landscape.

## Scene-owned rendering

Each scene can override the default render graph with a top-level `RenderPipeline` asset path:

```json
{ "RenderPipeline": "/renderPipeline/vector-sdf.json", "Objects": [] }
```

`Configs/render.json` configures the graphics backend, device/execution preferences and the default `pipeline`. Selection priority is `--pipeline` > scene `RenderPipeline` > `render.json` `pipeline` > built-in forward rendering. An absent or empty scene field uses the configured default, not the initial or previously opened scene's override. The selected initial pipeline is read before GPU initialization, including its frame-slot requirements. Switching to a graph with different frame-slot requirements requires restarting with that scene.

The older `scenes/vector-sdf-demo.json` and `scenes/particles-demo.json` virtual paths remain valid after moving their files from engine content into game content.
