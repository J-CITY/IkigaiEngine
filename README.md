<p align="center">
  <img src="screenshots/logo.png" width="300" alt="Ikigai Engine logo">
</p>

# Ikigai Engine

Ikigai Engine is a cross-platform C++20 game engine and a learning project for real-time rendering, simulation, and engine architecture. Explore the implementation, open a demo scene in the built-in editor, or swap its rendering pipeline to see how the frame changes.

[Quick start](#quick-start) · [Features](#features) · [Platforms](#platforms) · [Source guide](#source-guide) · [Русский](README.ru.md)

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

From the repository root, the following commands build the OpenGL version and open the startup cube.

```powershell
.\run.cmd run_vs.py -p win -g opengl --build -t Release
.\out\windows\Release\IkigaiEngine.exe --render-backend=opengl
```

The default scene runs from `assets/`. Get optional shaders and demo descriptions with `run.cmd utils/assets/sync_packs.py init`. Use `run.cmd utils/assets/sync_packs.py install demo_sponza` for a published demo archive or `install --all` for all archives. [Content setup](utils/README.md#контент)

On Linux, use `sh ./run.sh run_vs.py -p linux -g opengl --build -t Release`. On macOS, use `sh ./run.sh run_vs.py -p mac -g metal --build -t Release`. The launchers prepare the project’s locked Python environment, platform dependencies, and content.

Open **Menu → Scenes** in the editor to switch between demos. Run the executable with `--help` for runtime options, or pass `run_vs.py --help` to the launcher for build options.

<details>
<summary><strong>Build options and CMake presets</strong></summary>

With the platform dependencies already prepared, configure and build directly with CMake. This Windows example enables Vulkan and 2D physics.

```powershell
cmake --preset windows -DUSE_OPENGL=OFF -DUSE_VULKAN=ON -DUSE_PHYSICS_2D=ON
cmake --build --preset windows-release --target IkigaiEngine
```

The default build and output directories are `build/<platform>/` and `out/<platform>/<configuration>/`. Use `--list-presets` to list the launcher presets, `-DNAME=VALUE` to override CMake options, and `--skip-setup` to use an environment you prepared yourself. The `core-windows`, `core-linux`, and `core-mac` presets build standalone libraries without a graphics SDK.

[CMake presets](CMakePresets.json) · [Feature defaults](cmake/EngineOptions.cmake)

</details>

## External desktop games

Configure a separate build tree with `-DIKIGAI_GAME_PROJECT=/absolute/path/to/game`. CMake loads the game's own project after configuring the engine modules. The game project receives the existing executable target in `IKIGAI_GAME_TARGET` and supplies its own main, module libraries and content staging. With the option empty the engine builds its usual editor application.

In the game's entry point, pass a `CORE::PlatformContext` to `RunApplication`. Its `game.initialScene` sets the default scene, `game.mountContent` mounts the game's resources before the scene pipeline is selected, and `game.update` runs on the main thread with the current scene and frame delta in seconds. A custom content mount starts from the engine's shared resources. Keep game code, content packs and scenario tests in the game repository.

## Features

Expand any feature for a short description, a source or demo link, and a preview where available. Availability depends on the build options, graphics backend, and device capabilities.

### Rendering

<details>
<summary><strong>Data-driven render pipelines and render graph</strong></summary>

Choose a JSON pipeline per scene or override it with `--pipeline`. The render graph compiles pass dependencies and resource lifetimes, with support for transient resource aliasing.

[Example pipeline](assets/engine/renderPipeline/migrated.json) · [Graph compiler](src/engine/renderModule/renderGraph/renderGraphCompiler.h)

![Render pipeline demo with three shaded cubes and the in-engine overlay](screenshots/1.png)

</details>

<details>
<summary><strong>Forward and deferred shading, PBR materials, and shadows</strong></summary>

Use forward or deferred rendering with physically based materials, image-based lighting, and shadow maps. Material and shader assets let a scene use custom shading.

Select [clustered lighting](assets_packs/clustered_lighting/renderPipeline/clustered.json) in the scene or use `--pipeline /renderPipeline/clustered.json`. The preset extends `migrated.json`. A compute shader builds light masks for deferred shading and transparency on desktop OpenGL, Vulkan, DirectX 12 and Metal. The shader pack ships on Windows, Linux, macOS and iOS. With a perspective camera, finite point and spot lights fade to zero over the last 10% of their range. This mode is off by default.

[PBR material descriptor](src/engine/renderModule/materials/pbrMaterialDescriptor.h) · [Lighting pipeline](assets/engine/renderPipeline/lighting-demo.json)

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

</details>

<details>
<summary><strong>Post-processing</strong></summary>

Pipeline passes include HDR tone mapping, bloom, SSAO, motion blur, light shafts, and anti-aliasing. In `/renderPipeline/post-volumes.json`, the camera blends exposure settings, color LUTs, and vignette parameters as it moves between volumes.

On desktop, launch `--scene=scenes/material-studio.json` to compare [materials, projected decals and grading profiles](docs/post-process-volumes.md). Use [render scale, dynamic resolution and TAAU](docs/render-scale.md) to adjust the GPU workload.

[Post-processing pipeline](assets/engine/renderPipeline/migrated-all-post.json)

</details>

<details>
<summary><strong>Upscaling and frame generation</strong></summary>

Windows Vulkan and DirectX 12 builds can opt into NVIDIA DLSS and AMD FSR with the corresponding SDKs and hardware. The launcher exposes independent `--dlss-sr`, `--fsr-sr`, `--dlss-fg`, and `--fsr-fg` flags.

[Upscaler integration](cmake/Upscalers.cmake)

</details>

<details>
<summary><strong>Terrain, atmosphere, and weather</strong></summary>

Generate tiled terrain with level of detail and instanced grass. The environment demo combines a pond, sky, clouds, and rain with live controls for time of day, wind, and weather.

[Environment demo scene](assets/game/scenes/environment-demo.json) · [Surface module](src/engine/surfaceModule)

![Terrain, atmosphere, and weather](screenshots/8.png)

</details>

<details>
<summary><strong>Vector graphics and in-game UI</strong></summary>

Compose scene UI with scalable SDF text, Bézier curves, gradients, strokes, and hierarchical clipping.

Open **Menu → Scenes → GUI - Responsive Settings** with the `gui` pack installed. Resize the window to see the panels reflow using [Flex layout](src/engine/guiModule/flexLayout.h). Switch to the high-contrast theme or adjust Master, Music and SFX. The sliders change the live mixer for the current session.

In **Menu → Scenes → GUI - Inventory Grid**, select an item and resize the window. The [grid](src/engine/guiModule/gridLayout.h) keeps the selection as columns change. Both demos switch between Russian and English using the button in the header.

In **Menu → Scenes → GUI - World and Masks**, toggle the checkbox on the angled panel with a mouse or a Quest controller trigger. The examples on the left show [ClipComponent masks](src/engine/guiModule/ROADMAP.md#фигурное-отсечение-и-ввод-в-3d), including a concave polygon and a PNG alpha channel.

[Vector UI demo scene](assets/game/scenes/gui-demo.json) · [Vector graphics module](src/engine/vectorGraphicsModule)

![Vector UI demo showing Latin and Cyrillic SDF text, curves, gradients, and clipping](screenshots/3.png)

</details>

### Simulation and gameplay

<details>
<summary><strong>Skeletal animation and character traversal</strong></summary>

[Hair simulation](docs/hair.md) drives hair cards and spring bones. The [mannequin scene](assets_packs/hair/scenes/hair-cards.json) shows wind gusts and contact with the head and shoulders.

Blend skeletal clips with blend spaces and state graphs. The third-person desktop demo uses the character motor and animation system for locomotion, vaulting, and mantling.

[Skeletal animation module](src/engine/skeletalModule) · [Third-person demo scene](assets/game/third-person-traversal-demo.json)

![Third-person character grabbing and climbing a ledge](screenshots/4.gif)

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
<summary><strong>Ragdolls</strong></summary>

Drive a skinned character from constrained 3D rigid bodies. Ragdoll components can switch a character from animation to simulation.

[Ragdoll demo scene](assets/game/scenes/ragdoll-demo.json) · [Ragdoll system](src/engine/coreModule/ecs/systems/ragdollSystem.cpp)

![Two articulated ragdolls tumbling beside a stepped platform](screenshots/7.gif)

</details>

<details>
<summary><strong>Destructible meshes</strong></summary>

Slice supported meshes at runtime and turn detached pieces into physics bodies. The runtime supports plane cuts, prepared concave meshes, and support anchors.

[Destruction module](src/engine/destructionModule)

</details>

<details>
<summary><strong>Particles</strong></summary>

Emit billboards or mesh particles in world space and use screen-space emitters for 2D effects.

[Particle demo scene](assets/game/scenes/particles-demo.json) · [Particle module](src/engine/particleModule)

</details>

<details>
<summary><strong>Behavior trees and input actions</strong></summary>

Build AI behaviors with tasks, decorators, services, and a blackboard. Map player controls to named actions through an input asset.

[AI module](src/engine/aiModule) · [Default input bindings](assets/engine/Configs/input.input)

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

</details>

<details>
<summary><strong>Lua, IkigaiScript, and JSON tool windows</strong></summary>

Attach Lua or IkigaiScript components to scenes. Define editor and debug windows in JSON with C++, Lua, or IkigaiScript controllers. In builds with JSON views enabled, **F8** opens the window manager.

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

| Target | Graphics APIs | Launcher platform |
| --- | --- | --- |
| Windows | OpenGL, Vulkan, DirectX 12 | `win` |
| Linux | OpenGL, Vulkan | `linux` |
| macOS | Metal, Vulkan via MoltenVK, OpenGL | `mac` |
| iOS | Metal, OpenGL ES | `ios` |
| Android | OpenGL ES 3.0 / 3.1 / 3.2 | `android` |
| Meta Quest | OpenGL ES 3.2 or Vulkan 1.3+ with OpenXR | `quest` |
| Web | WebGL 2 via Emscripten / WebAssembly | `web` |

Vulkan, DirectX 12 and Metal default to `--render-executor=pipelined` with two frames in flight. OpenGL defaults to `immediate`. Explicit executor settings in the CLI or `render.json` take priority. Pipelining overlaps CPU and GPU work. The separate Windows option `USE_GPU_DRIVEN` enables GPU scene submission on Vulkan and DirectX 12.

Pass `-p` to select a launcher platform and `-g` to include graphics backends. At runtime, `--render-backend=<backend>` selects a compiled backend and overrides the setting in `/Configs/render.json`. Android and Quest accept `--abi`. Use `--esVer` for Android. For Web, use `--run` to open the built version with Emscripten’s local runner.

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
