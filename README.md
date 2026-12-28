# Ikigai Engine

<p align="center">
  <img src="screenshots/logo.png" width="512" alt="Ikigai Engine">
</p>

Ikigai is a cross-platform C++20 game engine. Build 2D and 3D scenes, script gameplay in Lua or IkigaiScript, and playtest directly in the editor. Use the render graph and frame debugger to see how each pass contributes to the final image.

[Quick start](#quick-start) · [Demo scenes](#open-a-showcase-scene) · [Features](#features) · [Platforms](#platforms) · [Source guide](#source-guide) · [Русский](README.ru.md)

![Summer Meadow in the Ikigai editor with the scene hierarchy, environment controls and asset browser](screenshots/readme/editor-meadow.jpg)

<table>
  <tr>
    <td width="33%" align="center"><img src="screenshots/readme/lantern-terrace.gif" alt="Lanterns glowing over a tiled path at sunset" width="100%"><br><strong>Lantern Terrace</strong></td>
    <td width="33%" align="center"><img src="screenshots/readme/drifting-boat.gif" alt="A rowboat rising and falling on ocean waves" width="100%"><br><strong>Drifting Boat</strong></td>
    <td width="33%" align="center"><img src="screenshots/readme/particles.gif" alt="Fire, smoke, an explosion and branching lightning" width="100%"><br><strong>Particle effects</strong></td>
  </tr>
  <tr>
    <td width="33%" align="center"><a href="screenshots/readme/ue-motion-matching.jpg"><img src="screenshots/readme/motion-matching.gif" alt="A mannequin accelerates, turns and runs back across the training ground" width="100%"></a><br><strong>Motion Matching</strong></td>
    <td width="33%" align="center"><a href="screenshots/readme/ue-active-ragdoll.jpg"><img src="screenshots/readme/ue-active-ragdoll.gif" alt="A shove sends the mannequin tumbling mid-jump before it lands and gets back up" width="100%"></a><br><strong>Active Ragdoll</strong></td>
    <td width="33%" align="center"><a href="screenshots/knockdown-combat.png"><img src="screenshots/readme/knockdown.gif" alt="The player picks up a bat and knocks a purple Sprout down with one swing" width="100%"></a><br><strong>Knockdown</strong></td>
  </tr>
  <tr>
    <td width="33%" align="center"><a href="screenshots/readme/adam-airlock.jpg"><img src="screenshots/readme/adam-airlock.gif" alt="The airlock opens and ADAM walks between two guards" width="100%"></a><br><strong>ADAM · Airlock</strong></td>
    <td width="33%" align="center"><a href="screenshots/readme/time-ghost-journey.jpg"><img src="screenshots/readme/time-ghost-journey.gif" alt="A masked traveler crosses a field beneath power lines as the camera moves in for a close-up" width="100%"></a><br><strong>Time Ghost · Journey</strong></td>
    <td width="33%" align="center"><a href="screenshots/readme/time-ghost-battle.jpg"><img src="screenshots/readme/time-ghost-battle.gif" alt="A shell explodes beside soldiers crossing a smoky field" width="100%"></a><br><strong>Time Ghost · Battle</strong></td>
  </tr>
</table>

All scenes were captured in Ikigai. **Motion Matching** and **Active Ragdoll** use the mannequin from Unreal Engine’s Game Animation Sample. **Knockdown** uses the same skeleton for Sprout. The **ADAM** and **Time Ghost** cutscenes use assets from Unity’s demos.

**F10** toggles the docked viewport. **F5** plays a temporary copy of the scene.

## CI

[![Renderer production checks](https://github.com/J-CITY/IkigaiEngine/actions/workflows/renderer-core.yml/badge.svg?branch=ecs)](https://github.com/J-CITY/IkigaiEngine/actions/workflows/renderer-core.yml?query=branch%3Aecs)
[![Additional platform builds](https://github.com/J-CITY/IkigaiEngine/actions/workflows/additional-platforms.yml/badge.svg?branch=ecs)](https://github.com/J-CITY/IkigaiEngine/actions/workflows/additional-platforms.yml?query=branch%3Aecs)

Additional platform builds run on demand.

## Quick start

You’ll need Git, CMake 3.22+, a C++20 toolchain, and internet access for the initial dependency and asset setup. On Windows, install Visual Studio 2022 with the **Desktop development with C++** workload.

```sh
git clone https://github.com/J-CITY/IkigaiEngine.git
cd IkigaiEngine
```

To fetch the project documentation and shared agent skills at the revisions pinned by this checkout, run `git submodule update --init -- docs .agents`. Repeat this after pulling changes to either submodule.

Codex reads skills from `.agents/skills/`. For Claude Code, run `python utils/link_claude_skills.py` (`python3` on Linux and macOS). The script creates local links in `.claude/skills/` and can be rerun to pick up new skills. It stops if an existing path points elsewhere.

From the repository root, the following commands build the OpenGL version and open the startup cube.

```powershell
.\run.cmd run_vs.py -p win -g opengl --build -t Release
.\out\windows\Release\IkigaiEngine.exe --render-backend=opengl
```

The default scene runs from `assets/`. Get optional shaders and demo descriptions with `run.cmd utils/assets/sync_packs.py init`. Use `run.cmd utils/assets/sync_packs.py install demo_sponza` for a published demo archive or `install --all` for all archives. [Content setup](utils/README.md#контент)

On Linux, use `sh ./run.sh run_vs.py -p linux -g opengl --build -t Release`. On macOS, use `sh ./run.sh run_vs.py -p mac -g metal --build -t Release`. The launchers prepare the project’s locked Python environment, platform dependencies, and content.

Open **Menu → Scenes** in the editor to switch between demos. Run the executable with `--help` for runtime options, or pass `run_vs.py --help` to the launcher for build options.

### Open a showcase scene

With the required packs installed, pass a scene path to the executable. For example, add `--scene=scenes/lantern-terrace.json` to the launch command above. The editor screenshot was captured on Windows with OpenGL and the first row of GIFs with Vulkan.

| Scene | Desktop pack | What to try |
| --- | --- | --- |
| `summer-meadow.json` · `alpine-river.json` | `demo_meadow` | Move the sun in **Environment** and watch the shadows cross the path. |
| `lantern-terrace.json` | `demo_render2d` | Fill the gap in the walkway with **Window → Tile painter**. |
| `drifting-boat.json` | `demo_boat` | Compare the boat’s pitch with the passing waves. Requires 3D physics. |
| `vfx-demo.json` | `demo_vfx` | Open **Window → Render Graph Editor → Active** to see the particle pass. |

The last two rows of the gallery use local assets that `install --all` skips. Select any of these GIFs to open a full-resolution screenshot.

- **UE Motion Matching**, **Active Ragdoll** and **Knockdown** use `demo_third_person`. Pass `--scene=third-person/game-animation-sample/mannequin/preview.json` or replace `preview.json` with `active-ragdoll.json` or `knockdown.json`.
- **ADAM** (`demo_adam`) and **Time Ghost** (`demo_time_ghost`) were captured with Vulkan. Use `--render-backend=vulkan` and pass `scenes/adam-airlock.json`, `scenes/time-ghost-journey.json` or `scenes/time-ghost-battle.json` to `--scene`.

Run `run.cmd utils/assets/sync_packs.py status` to check availability. Packs marked `local` need a separately supplied ZIP. Alpine River requires the newer `demo_meadow` scene files and archive v7. See the [scene catalogue](assets/game/scenes/README.md) and [pack setup](utils/README.md#контент).

<details>
<summary><strong>Build options and CMake presets</strong></summary>

With the platform dependencies already prepared, configure and build directly with CMake. This Windows example enables Vulkan and 2D physics.

```powershell
cmake --preset windows -DUSE_OPENGL=OFF -DUSE_VULKAN=ON -DUSE_PHYSICS_2D=ON
cmake --build --preset windows-release --target IkigaiEngine
```

The default build and output directories are `build/<platform>/` and `out/<platform>/<configuration>/`. Use `--list-presets` to list the launcher presets, `-DNAME=VALUE` to override CMake options, and `--skip-setup` to use an environment you prepared yourself. The `core-windows`, `core-linux`, and `core-mac` presets build standalone libraries without a graphics SDK.

Set `--use-editor` and `--use-cheats` independently. For a Release build with cheats and no editor, pass `--use-editor off --use-cheats on` or use `-DUSE_EDITOR=OFF -DUSE_CHEATS=ON` in CMake. The default `USE_CHEATS=AUTO` enables cheats in Debug on supported platforms. CMake derives `USE_IMGUI` from these [two switches](src/engine/editorModule/EDITOR_EXTENSIONS_PLAN.md). Set both to `OFF` to build without ImGui. Quest supports neither feature.

Press **F2** to open the [Cheats panel](src/engine/cheatModule/CHEATS.md) in Edit, Play or a standalone game. **F7** toggles guard attacks in the arena. Add Lua and IkigaiScript widgets with **Script Editor → New UI → cheats → Embed in Cheats panel**. Native commands also work with both scripting languages disabled.

[CMake presets](CMakePresets.json) · [Feature defaults](cmake/EngineOptions.cmake)

</details>

## External desktop games

Configure a separate build tree with `-DIKIGAI_GAME_PROJECT=/absolute/path/to/game`. CMake loads the game's own project after configuring the engine modules. The game project receives the existing executable target in `IKIGAI_GAME_TARGET` and supplies its own main, module libraries and content staging. With the option empty the engine builds its usual editor application.

In the game's entry point, pass a `CORE::PlatformContext` to `RunApplication`. Its `game.initialScene` sets the default scene, `game.mountContent` mounts the game's resources before the scene pipeline is selected, and `game.update` runs on the main thread with the current scene and frame delta in seconds. A custom content mount starts from the engine's shared resources. Keep game code, content packs and scenario tests in the game repository.

## Features

[Rendering](#rendering) · [Simulation and gameplay](#simulation-and-gameplay) · [Engine and tools](#engine-and-tools)

Expand a topic for demos and source links. Availability depends on the build options, graphics backend and hardware.

### Rendering

<details>
<summary><strong>Data-driven render pipelines and render graph</strong></summary>

Choose a JSON pipeline per scene or override it with `--pipeline`. The render graph compiles pass dependencies and resource lifetimes, with support for transient resource aliasing.

[Example pipeline](assets/engine/renderPipeline/migrated.json) · [Graph compiler](src/engine/renderModule/renderGraph/renderGraphCompiler.h)

In **Window → Render Graph Editor**, choose **Active → Arrange → Fit**. In the [particle pipeline](assets/game/renderPipeline/particles-demo.json), follow `VectorColor` from `WorldParticles` through the UI pass to `Present`. The execution plan below the graph shows the order of all four passes.

![Render Graph Editor showing particle passes, texture connections and the execution plan](screenshots/readme/render-graph.png)

</details>

<details>
<summary><strong>Forward and deferred shading, PBR materials, and shadows</strong></summary>

Use forward or deferred rendering with physically based materials, image-based lighting, and shadow maps. Material and shader assets let a scene use custom shading.

Select [clustered lighting](src/engine/renderModule/renderGraph/clusteredLighting.cpp) in the scene or use `--pipeline /renderPipeline/clustered.json`. The preset extends `migrated.json`. A compute shader builds light masks for deferred shading and transparency on desktop OpenGL, Vulkan, DirectX 12 and Metal. The shader pack ships on Windows, Linux, macOS and iOS. With a perspective camera, finite point and spot lights fade to zero over the last 10% of their range. This mode is off by default.

[PBR material descriptor](src/engine/renderModule/materials/pbrMaterialDescriptor.h)

The [lighting pipeline](assets/engine/renderPipeline/lighting-demo.json) includes cascaded shadows, PCSS soft shadows and GTAO. **Layered Materials - Weathered Car** combines turquoise paint and rust on the same bodywork. Compare the highlights on the hood with the worn edges of the doors.

![Layered paint and rust on a turquoise sports car](screenshots/readme/weathered-car.jpg)

</details>

<details>
<summary><strong>Hybrid ray tracing</strong></summary>

Combine rasterized geometry with hardware ray-traced shadows, ambient occlusion, reflections, and diffuse global illumination on supported Vulkan and DirectX 12 devices. The full Pica Pica demo uses a ray-tracing-capable Vulkan GPU and the desktop demo assets.

[Pica Pica demo notes](assets/game/scenes/pica-pica-demo.md) · [Ray tracing implementation](src/engine/renderModule/gameRayTracing.cpp)

![Pica Pica diorama demonstrating hybrid physically based rendering](screenshots/2.png)

</details>

<details>
<summary><strong>Screen-probe global illumination</strong></summary>

Estimate diffuse indirect light with screen-space probes and temporal filtering. Experimental paths use ray queries, irradiance probes, or cooked signed distance fields, depending on the pipeline.

[Screen-probe settings](src/engine/renderModule/renderGraph/screenProbeSettings.h)

Open `scenes/screen-probe-room.json` with Vulkan. Toggle **Indirect lighting** and compare the floor near the two colored walls.

![Vulkan screen-probe test room with red and green walls](screenshots/readme/probe-room.jpg)

</details>

<details>
<summary><strong>GPU-driven rendering</strong></summary>

GPU scene submission on Windows Vulkan and DirectX 12 includes culling and indirect draws for regular meshes.

[GPU scene](src/engine/renderModule/gpuScene.h)

</details>

<details>
<summary><strong>Virtual geometry</strong></summary>

Cook meshes into clustered `.vmesh` assets and explore screen-space LOD selection, occlusion culling, and page streaming.

[Virtual geometry module](src/engine/virtualGeometryModule)

Open `scenes/virtual-geometry-gallery.json` with Vulkan or DirectX 12. Select **Near**, set **Color by → LOD level** and adjust **LOD error**. Watch the boundaries move across the center ring as the triangle count changes. Other backends display fallback meshes.

![The center ring mixes green and blue clusters, while the distant left ring mixes blue and yellow](screenshots/readme/virtual-geometry.jpg)

**Green** marks LOD 0 (finest), **blue** LOD 1 and **yellow** LOD 2. This Vulkan capture uses a 7.6 px error threshold. Each ring can display several levels at once.

</details>

<details>
<summary><strong>Post-processing</strong></summary>

Pipeline passes include HDR tone mapping, bloom, SSAO, motion blur, light shafts, and anti-aliasing. In `/renderPipeline/post-volumes.json`, the camera blends exposure settings, color LUTs, and vignette parameters as it moves between volumes.

See [post-process volumes and color grading](src/engine/coreModule/ecs/systems/postProcessVolumeSystem.cpp), [projected decals](src/engine/renderModule/renderGraph/projectedDecals.cpp) and [render scale, dynamic resolution and TAAU](src/engine/renderModule/renderGraph/renderScale.h).

[Post-processing pipeline](assets/engine/renderPipeline/migrated-all-post.json)

</details>

<details>
<summary><strong>Upscaling and frame generation</strong></summary>

Windows Vulkan and DirectX 12 builds can opt into NVIDIA DLSS and AMD FSR with the corresponding SDKs and hardware. The launcher exposes independent `--dlss-sr`, `--fsr-sr`, `--dlss-fg`, and `--fsr-fg` flags.

[Upscaler integration](cmake/Upscalers.cmake)

</details>

<details>
<summary><strong>Terrain, atmosphere, and weather</strong></summary>

In **Alpine River**, a winding river cuts through a spruce valley below snow-covered peaks. Terrain brushes shape the channel and banks. The mountain material uses elevation and slope to keep snow on ledges and expose steep rock faces.

![Alpine River in Ikigai Engine, looking across a bend in the river toward forested foothills and snow-covered peaks](screenshots/alpine-river.png)

Open **Menu → Scenes → Alpine River** on desktop with the [`demo_meadow` pack](#open-a-showcase-scene) installed.

Generate tiled terrain with level of detail and instanced grass. The environment demo combines a pond, sky, clouds, and rain with live controls for time of day, wind, and weather.

[Environment demo scene](assets/game/scenes/environment-demo.json) · [Surface module](src/engine/surfaceModule)

![Terrain, atmosphere, and weather](screenshots/8.png)

For larger worlds, **Scene Hierarchy → Streaming grid** loads prefabs by cell and can [generate terrain tiles](src/engine/sceneModule/sceneStreaming.cpp) as the camera moves.

</details>

<details>
<summary><strong>2D lighting, parallax and tilemaps</strong></summary>

In **Lantern Terrace**, the sky, mountains and pines move on separate parallax layers. Lanterns light the path and a pillar blocks the light. Open **Window → Tile painter**, select **Stone terrace** and use brush **1** to repair the walkway. The [2D renderer](src/engine/render2dModule/README.md) supports animated sprites, autotiling and optional tile collisions.

![Lanterns, a flowering cherry tree and a gap in the stone terrace](screenshots/readme/lantern-terrace.png)

</details>

<details>
<summary><strong>Shell fur and hair simulation</strong></summary>

In **Fur - Rabbit**, change **Fur length**, **Density** and **Shells** to see how successive layers build up the silhouette around the ears. For longer strands, open `scenes/hair-cards.json` from the `hair` pack. The [hair solver](src/engine/coreModule/ecs/systems/hairSolver.cpp) responds to wind and contact with the mannequin’s head and shoulders.

![Layered fur along the rabbit’s ears and back](screenshots/readme/shell-fur.jpg)

</details>

<details>
<summary><strong>Vector graphics and in-game UI</strong></summary>

Compose scene UI with scalable SDF text, Bézier curves, gradients, strokes, and hierarchical clipping.

Open **Menu → Scenes → GUI - Responsive Settings** with the `gui` pack installed. Resize the window to see the panels reflow using [Flex layout](src/engine/guiModule/flexLayout.h). Switch to the high-contrast theme or adjust Master, Music and SFX. The sliders change the live mixer for the current session.

In **Menu → Scenes → GUI - Inventory Grid**, select an item and resize the window. The [grid](src/engine/guiModule/gridLayout.h) keeps the selection as columns change. Both demos switch between Russian and English using the button in the header.

In **Menu → Scenes → GUI - World and Masks**, toggle the checkbox on the angled panel with a mouse or a Quest controller trigger. The examples on the left show [ClipComponent masks](src/engine/guiModule/ROADMAP.md#фигурное-отсечение-и-ввод-в-3d), including a concave polygon and a PNG alpha channel.

[Vector UI demo scene](assets/game/scenes/gui-demo.json) · [Vector graphics module](src/engine/vectorGraphicsModule)

![Vector UI demo showing Latin and Cyrillic SDF text, curves, gradients, and clipping](screenshots/3.png)

![Inventory grid with a selected map and a language switch](screenshots/readme/inventory.png)

</details>

### Simulation and gameplay

<details>
<summary><strong>Skeletal animation, motion matching and character traversal</strong></summary>

In **Third Person - UE Motion Matching**, Ikigai selects clips from the Unreal Engine Game Animation Sample by matching the character’s current pose and intended trajectory. Watch the footwork as the player turns and slows down.

![The UE mannequin accelerates, changes direction and comes to a stop](screenshots/readme/motion-matching.gif)

The [animation module](src/engine/skeletalModule) also supports blend spaces and state graphs. [Motion warping](src/engine/skeletalModule/motionWarping.cpp) adjusts root motion to reach a target, such as a seat. **Facial Expressions** uses morph targets for expressions and speech.

[Motion matching setup](src/engine/skeletalModule/MOTION_PROFILE.md) · [Traversal demo](assets/game/third-person-traversal-demo.json) · [Ledge climb (GIF)](screenshots/4.gif)

</details>

<details>
<summary><strong>Spine animation and directional sprites</strong></summary>

Compare the same walk cycle from three angles in [Directional Spine](screenshots/readme/directional-spine.jpg). Mix clips or switch them with a state graph. **Layered Spine** lets you isolate the robot’s parts across eight views. In **Directional Rig**, rotate individual bones and compare poses.

![Three synchronized views of the walking robot in Directional Spine](screenshots/readme/directional-spine.gif)

</details>

<details>
<summary><strong>2D physics</strong></summary>

The optional 2D module simulates rigid bodies, contacts, and constraints, and includes solvers for soft bodies, cloth, and particle fluids. Enable it with `-DUSE_PHYSICS_2D=ON` to open the orthographic stacking demo.

[2D physics demo scene](assets/game/scenes/physics-2d-demo.json) · [2D physics module](src/engine/physics2dModule)

![Colored 2D rigid bodies falling and colliding in an orthographic view](screenshots/5.gif)

</details>

<details>
<summary><strong>3D physics</strong></summary>

The 3D physics module solves rigid-body contacts and constraints and includes solvers for soft bodies, cloth, and particle fluids. It is enabled by default with `USE_PHYSICS_3D`.

[3D physics demo scene](assets/game/scenes/physics-3d-demo.json) · [3D physics module](src/engine/physicsModule)

![Colored 3D rigid bodies colliding and tumbling on a platform](screenshots/6.gif)

</details>

<details>
<summary><strong>Vehicles, waves and buoyancy</strong></summary>

Choose **Menu → Scenes → Riviera Rush** and press **F5**. Race downhill through six gates in this [coastal time trial](assets_packs/demo_riviera/README.md). Hold **RT** or **W** to start. Press **Y** or **R** to retry. Your best time, splits and ghost carry over between launches for the selected player profile.

The editor reads the [demo catalog](assets_packs/editor_ui/ui/demo-scenes.json) when you open **Menu → Scenes**. Add an entry with a unique `Label` and a virtual `Scene` path. Optional fields `RequiredAsset`, `Feature` and `RtPipeline` specify availability checks. Reopen the menu to see your changes.

![A yellow car drifts around a coastal bend in Riviera Rush](screenshots/readme/riviera-rush.gif)

To try the downhill setup in the editor, open [Vehicle proving ground](screenshots/readme/proving-ground.jpg) and select **Window → Vehicle workshop → Handling preset → Riviera Rush / downhill**. Tune the drivetrain, suspension and tire grip, then take the same bend again.

In **Drifting Boat**, a rigid body with `FloatOnWater` follows the [water surface](src/engine/coreModule/ecs/systems/waterSystem.cpp). Watch the bow pitch as a wave passes under the hull.

![A wooden boat pitching in the swell](screenshots/readme/drifting-boat.gif)

</details>

<details>
<summary><strong>Active ragdolls</strong></summary>

In **Knockdown - First Person**, walk up to a Sprout and press **F** to shove it. The active ragdoll tries to hold its pose. A strong enough push knocks it off balance and sends it into a simulated fall.

![A purple Sprout falls, rolls over and gets back on its feet after a shove](screenshots/readme/active-ragdoll.gif)

Try **Third Person - Active Ragdoll** to explore balance and recovery with the UE mannequin.

[Knockdown controls](src/engine/skeletalModule/BODY_DYNAMICS.md) · [Ragdoll system](src/engine/coreModule/ecs/systems/ragdollSystem.cpp) · [Basic demo](assets/game/scenes/ragdoll-demo.json) · [Passive ragdolls (GIF)](screenshots/7.gif)

</details>

<details>
<summary><strong>Destructible meshes</strong></summary>

Slice supported meshes at runtime and turn detached pieces into physics bodies. The runtime supports plane cuts, prepared concave meshes, and support anchors.

[Destruction module](src/engine/destructionModule)

Start with **Destruction Playground** for individual cuts. In [Destruction City](screenshots/readme/destruction-city.jpg), a rocket hit knocks out part of a brick facade. Watch the unsupported sections above the storefronts collapse into the street.

![A brick facade breaks apart and sections of the upper floors tumble into the street](screenshots/readme/destruction-city.gif)

</details>

<details>
<summary><strong>Particles</strong></summary>

Emit billboards or mesh particles in world space and use screen-space emitters for 2D effects.

[Particle demo scene](assets/game/scenes/particles-demo.json) · [Particle module](src/engine/particleModule)

In `vfx-demo.json`, compare continuous emission with the timed bursts that form the flash, shockwave, fireball and fragments. Use the [Particle Editor](src/engine/editorModule/particleEditor.cpp) to change emitter curves, collisions and event routes.

![Fire and smoke beside a repeating explosion and a lightning strike](screenshots/readme/particles.gif)

</details>

<details>
<summary><strong>Navigation, perception, behavior trees and input actions</strong></summary>

Build AI behaviors with tasks, decorators, services, and a blackboard. Map player controls to named actions through an input asset.

[AI module](src/engine/aiModule) · [Default input bindings](assets/engine/Configs/input.input)

In **AI - Dynamic NavMesh**, the blue agent hears a beacon, waits for the door and navigates around the blocks. **AI - 3D Flight** searches a voxel volume so the agent can fly over the wall. Inspect the running tree in **Behavior Tree Editor → Live instance**. [Navigation and perception](src/engine/aiModule/README.md)

![Blue agent passing through a sliding gate towards an amber beacon](screenshots/readme/navigation-gate.gif)

</details>

### Engine and tools

<details>
<summary><strong>ECS, scenes, prefabs, and reflection</strong></summary>

Organize runtime behavior in entities, components, and systems. Serialize scene hierarchies, save reusable subtrees as prefabs, and inspect reflected properties in tooling.

[Scene manager](src/engine/sceneModule/sceneManager.h) · [ECS example](src/EcsDemo.h) · [Reflection example](src/ReflectionDemo.h)

</details>

<details>
<summary><strong>In-engine editor</strong></summary>

The ImGui editor provides a scene hierarchy, component inspector, transform gizmos, material tools, and prefab workflows with undo and redo.

[Editor module](src/engine/editorModule)

- **Animation Editor** puts keyframes, skeletal clips, audio and camera cuts on one timeline.
- **Shader Graph Editor** builds materials visually. **Procedural Content Graph** edits generation rules.
- **[Visual Scripting Editor](src/engine/editorModule/VISUAL_SCRIPTING.md)** checks connections and types, then generates IkigaiScript.
- **Render Pass Inspector** and **Frame Debugger** let you inspect individual passes and their outputs.

</details>

<details>
<summary><strong>Shader Editor · Edit GLSL and apply it to a running scene</strong></summary>

Open **Window → Shader Editor** or choose **Edit GLSL** in the Material Editor. Try opening `/shaders/render/portable/startup.shader` in `scenes/scene.json`. Select **FRAGMENT** and add `Color.rgb = Color.bgr;` at the end of `main`.

| Shortcut | What changes |
| --- | --- |
| **Ctrl+Enter** · Compile | Checks the program with unsaved edits, including nested `#include` files. Compatible programs get a sphere or plane preview. |
| **Ctrl+Shift+Enter** · Compile & Apply | Updates loaded variants and the materials that use them in Edit or Play. Every object sharing the material changes together. |
| **Ctrl+S** · Save | Writes the active tab to disk. Save each changed file to keep the edits after restart. |

If a stage fails to compile or a uniform layout changes, the scene keeps its working shaders. Click a diagnostic to jump to the source line. To revert a live change, undo the edit and apply again.

![A custom fragment shader in Shader Editor with a striped sphere preview and the successful Compile & Apply result](screenshots/readme/shader-editor.png)

[GLSL editing and live updates](src/engine/editorModule/SHADER_EDITOR.md)

</details>

<details>
<summary><strong>Lighting Bake · Bake the current scene with Blender Cycles</strong></summary>

1. In Edit, open **Window → Lighting Bake**. Select Blender and a writable pack. The editor includes unsaved scene changes in the bake.
2. Select static geometry in **Scene**. Use **Probes → Fit selected geometry** for moving objects, **Lightmaps** for static surfaces and **Reflections** for local probes. **Generate UV2 in derived models** preserves the source meshes.
3. Run **Validate**. If the render graph needs a different profile, enable **Use compatible deferred profile** and validate again. Start **Bake**.
4. Compare **Original** and **Baked** from the same camera. **Indirect only** isolates the diffuse contribution on the standard profile. **Apply to scene** creates one undoable edit. Save the scene separately.

![Lighting Bake shows the bounds of a 6 × 3 × 6 probe grid in a courtyard and the baked preview](screenshots/readme/lighting-probes.png)

Ship the generated version directory and its dependencies, including the `baked_lighting` pack. The game reads the results without Blender or the editor.

[Bake settings, previews and delivery](src/engine/editorModule/LIGHTING_BAKE.md)

</details>

<details>
<summary><strong>Connect an AI agent to the editor with MCP</strong></summary>

Ask an agent for the intensity of a selected point light. Change the value in the Inspector and ask again. The desktop editor exposes the live scene through a local Model Context Protocol (MCP) server, so the agent can see changes before you save.

Choose a profile next to **Start MCP**, then start the server. **Read Only** lets the agent inspect the scene. **Edit Scene** adds point light intensity edits and Undo/Redo for the agent's own commands. **Extended** adds object creation and deletion, transforms, logs, profiling and scene previews. Use **Stop MCP** to disconnect clients before changing profiles.

![MCP access profiles in the Ikigai Editor menu bar](screenshots/readme/editor-mcp.png)

[Connect Codex, Claude Code or a local model (Ollama or LM Studio)](src/engine/editorModule/mcp/CONNECT.md) · [Tool reference](src/engine/editorModule/mcp/README.md) (both in Russian)

</details>

<details>
<summary><strong>Cheats · A standalone menu with Lua and IkigaiScript widgets</strong></summary>

Press **F2** to see commands for the current scene. The game keeps running while the panel takes keyboard and mouse input. Search by name, category or ID, or type `Scripts` to see just the embedded widgets. **F2** closes the panel.

The panel, hotkeys and scripts share one command registry. In this example, Lua buttons change the car's finish and IkigaiScript reads the same values to draw the three bars. The native controls work even when both languages and `USE_JSON_VIEWS` are off.

![Standalone game with the F2 panel, native car controls, Lua finish presets and IkigaiScript indicators](screenshots/readme/cheats.png)

[Cheat commands and script examples](src/engine/cheatModule/CHEATS.md)

</details>

<details>
<summary><strong>Lua, IkigaiScript, and JSON tool windows</strong></summary>

Enable `USE_JSON_VIEWS` and at least one of `USE_LUA` or `USE_IKIGAI_SCRIPT`. Open **Window → Script Editor → New UI**, give the window a unique ID and choose its scope. The `editor` scope runs in Edit, `cheats` requires cheats and `shared` runs in Edit and in games with cheats.

Choose `cheats` and **Embed in Cheats panel (F2)** to generate a `UI.RegisterCheat` callback. Save with **Ctrl+S** under `/scripts/ui/windows/cheats/`. Pass `"cheats"` as the fourth argument to access the registry. You can also create a separate window with `UI.RegisterWindow` or [embed a custom widget in JSON](src/engine/imguiViewsModule/SCRIPT_WIDGETS.md).

![Script Editor showing the Lua callback that drives the Finish presets section of the adjacent Cheats panel](screenshots/readme/script-widgets.png)

Open **UI Views** with **F8** in Edit or **F6** in Play and standalone games with cheats to reopen windows and inspect script errors. **F8** remains available for the arena during gameplay.

[Scripting module](src/engine/scriptModule) · [JSON view runtime](src/engine/imguiViewsModule)

Open **Window → Script Editor**, double-click a `.lua` or `.ik` source in the Asset Browser, or choose **Edit source** on a script component. Use **Ctrl+S** to save and **Ctrl+Shift+S** to save a copy under `/scripts/`. Generated `.generated.ik` files are read-only.

With `USE_IKIGAI_SCRIPT=ON`, click a line number or press **F9** to toggle a breakpoint in the open `.ik` file. Choose the execution mode that fits the script.

- **Run** executes the editor buffer in a separate interpreter. **Debug** also pauses on entry. Select **VM** for bytecode execution. Use **F11** to step into a call, **F10** to step over it, and **Shift+F11** to step out. Select a stack frame to inspect variables and evaluate a watch expression. Standalone execution runs top-level code without scene bindings.
- **Play** uses the scene's own script instances, including `owner` and lifecycle callbacks. Save the source and leave its editor open. The first matching instance captures the stack and values just before the statement. The scene finishes the frame before pausing, so the viewport can show later changes. Use the scene toolbar to resume or advance one frame. Closing the editor disarms these breakpoints.

**IkigaiScript ahead-of-time compilation (AOT)** produces bytecode for the VM. With `USE_IKIGAI_SCRIPT=ON`, native builds expose a separate compiler target. On Windows, run these commands from the repository root.

```powershell
cmake --build build/windows --config Release --target IkigaiScriptCompiler
./build/windows/tools/Release/IkigaiScriptCompiler.exe assets/game/scripts/Controller.ik build/windows/stage/scripts/Controller.ikbc
```

Include the output in game content or the appropriate pack at the virtual path `/scripts/Controller.ikbc`. The staging directory is not mounted automatically. Set `"Path": "Controller.ikbc"` on `IkigaiScriptComponent`. Use the full virtual path in a predicate's `Path` or an IkigaiScript JSON view's `controller.path`.

The extension selects the format. Component names `Controller` and `Controller.ik` still load source. Explicit `.ikbc` paths work without source and report errors without falling back to `.ik`. Recompile the watched `.ikbc` for hot reload. Use trusted files built with the matching engine compiler and rebuild them after VM updates. The compiler writes IKBC v6 for chunks with a source map and v5 otherwise. The loader accepts versions 1 through 6. The compiler needs to know native module names to distinguish module functions from object methods. Register new engine modules in `utils/tools/ikigaiScriptCompiler.cpp` as well as in the runtime. Imported modules are packaged separately.

</details>

<details>
<summary><strong>Spatial audio</strong></summary>

SoLoud provides 2D and positional 3D playback, streamed audio, and mixer buses.

[Audio module](src/engine/audioModule)

</details>

<details>
<summary><strong>Virtual file system, content packs, and player profiles</strong></summary>

The virtual file system mounts core assets and feature packs under shared paths. The content service handles ZIP packages and updates, and player profiles store writable data separately from mounted assets.

[Content service](src/engine/resourceModule/contentService.h) · [Player profiles](src/engine/resourceModule/playerProfile.h) · [Asset sync tool](utils/assets/sync_packs.py)

</details>

<details>
<summary><strong>Networking</strong></summary>

Use TCP and UDP on native targets and HTTP or WebSocket transports on supported native and browser builds. Native HTTPS and WSS use the optional OpenSSL integration.

[Gameplay replication](src/engine/networkModule/replication.h) supports an authoritative UDP server, replicated poses and velocities, interpolation of remote players, local prediction and reconciliation. The default simulation runs at 50 Hz and sends 25 full snapshots per second.

[Network module](src/engine/networkModule) · [Network build options](cmake/Networking.cmake)

</details>

<details>
<summary><strong>Meta Quest and OpenXR</strong></summary>

The Quest application uses OpenXR for immersive rendering and controller input. The launcher builds one graphics backend per APK through Gradle. For a standalone Quest 3 Vulkan debug build without network dependencies, run

```sh
python run_vs.py -p quest -g vulkan -t Debug -D USE_NETWORK=OFF -o out/quest-vulkan --build
```

The debug APK was built with NDK 28.2.13676358 and CMake 3.31.6. Gradle selects the toolchain unless you specify versions in the generated project.

Use `-g opengl` for the GLES build. Vulkan needs API 1.3, dynamic rendering, synchronization2 and `XR_KHR_vulkan_enable2`. The runtime selects the GPU. The default renders each eye separately. In `/Configs/render.json`, `xrSamples` requests 1 (default), 2 or 4 samples. `xrMultiview` defaults to false. Enable it for the startup forward shader and GUI only. Other vertex shaders must select their eye matrices using `gl_ViewIndex`. Fixed foveation (`foveation` set to `Low`, `Medium` or `High`) needs runtime and fragment density map support. Verify stereo, frame time and memory on the headset before enabling these options together.

[Quest build](cmake/quest/CMakeLists.txt) · [OpenXR input](src/engine/windowModule/window/oxrInput.cpp)

</details>

<details>
<summary><strong>Profiling, logging, and frame capture</strong></summary>

Inspect frame timings and logs in the editor. Capture a PNG from the frame or a named render target through the screenshot service. A standalone Windows crash reporter is available as an optional tool.

[Profiler](src/engine/profilerModule) · [Screenshot service](src/engine/captureModule) · [Crash reporter](testModule/tools/crashReporter)

</details>

## Platforms

| Platform | OpenGL | Vulkan | DirectX 12 | Metal | OpenGL ES | WebGL 2 | `-p` |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | --- |
| Windows | ✅ | ✅ | ✅ | — | — | — | `win` |
| Linux | ✅ | ✅ | — | — | — | — | `linux` |
| macOS | ✅ | ✅ | — | ✅ | — | — | `mac` |
| iOS | — | — | — | ✅ | ✅ | — | `ios` |
| Android | — | — | — | — | ✅ | — | `android` |
| Meta Quest | — | ✅ | — | — | ✅ | — | `quest` |
| Web | — | — | — | — | — | ✅ | `web` |

- **macOS** runs Vulkan through MoltenVK.
- **Android** supports OpenGL ES 3.0, 3.1 and 3.2. Set `--esVer` to `3`, `3.1` or `3.2`.
- **Meta Quest** uses OpenXR with either OpenGL ES 3.2 or Vulkan 1.3+.
- **Web** builds use Emscripten to compile the engine to WebAssembly and render with WebGL 2.

Vulkan, DirectX 12 and Metal default to `--render-executor=pipelined` with two frames in flight. OpenGL defaults to `immediate`. Explicit executor settings in the CLI or `render.json` take priority. Pipelining overlaps CPU and GPU work. The separate Windows option `USE_GPU_DRIVEN` enables GPU scene submission on Vulkan and DirectX 12.

Pass `-p` to select a launcher platform and `-g` to include graphics backends. At runtime, `--render-backend=<backend>` selects a compiled backend and overrides the setting in `/Configs/render.json`. Android and Quest accept `--abi`. For Web, use `--run` to open the built version with Emscripten’s local runner.

## Source guide

| Path | What you’ll find |
| --- | --- |
| [`src/engine/`](src/engine) | Engine modules, from rendering and ECS to physics and tooling |
| [`assets/game/scenes/`](assets/game/scenes) | Demo scenes you can open in the editor or with `--scene` |
| [`assets/`](assets) and [`assets_packs/`](assets_packs) | Core and game assets, plus platform-specific feature and demo packs |
| [`cmake/modules/`](cmake/modules) | Explicit source manifests for engine modules and graphics backends |
| [`testModule/`](testModule) | Optional tests and tools, including the separate Windows crash reporter |

When reporting a bug, include the platform, graphics backend, and scene or steps needed to reproduce it. Format C++ changes with the repository’s [`.clang-format`](.clang-format) and register new engine files in the corresponding CMake module manifest.

## Thanks

Thanks to the authors of these projects:

- [diharaw/animation-system](https://github.com/diharaw/animation-system)
- [diharaw/hybrid-rendering](https://github.com/diharaw/hybrid-rendering)
- [MxEngine](https://github.com/asc-community/MxEngine)
- [im-neo-sequencer](https://gitlab.com/GroGy/im-neo-sequencer)
- [Overload](https://github.com/Overload-Technologies/Overload)
- [skygfx](https://github.com/okhmanyuk-ev/skygfx)
- [mtrebi/memory-allocators](https://github.com/mtrebi/memory-allocators) — memory allocator implementations.
- [GLM](https://github.com/g-truc/glm), [webgl-noise](https://github.com/ashima/webgl-noise) — the basis for the simplex noise implementation.

## License

Ikigai Engine is released under the [MIT License](LICENSE).
