# VFX gallery

Open **Menu → Scenes → VFX - Flame, Smoke, Explosion and Lightning** or run from the repository root.

```powershell
.\out\windows\Debug\IkigaiEngine.exe --scene scenes/vfx-demo.json
```

The scene uses an orthographic camera and the existing particles pipeline. Each effect is a separate `ParticleSystem3DComponent`. To reuse one, copy the component from [the scene](scenes/vfx-demo.json) onto an object in a scene with a transparent geometry pass. The four effects use local simulation space, so moving the object moves its live particles too. The stage is a separate backdrop used only for the gallery.

## What to change

The particle runtime schedules births and updates position, size, rotation and color. The renderer groups compatible particles and draws camera-facing quads. All materials here share the engine's particle vertex shader. The fragment shaders compute coverage and color procedurally using the default white texture.

| Effect | Particle simulation | Material |
| --- | --- | --- |
| [Flame](particles/vfx/flame.particle.json) | One anchored quad and a stream of rising embers. Change the ember rate and velocity to adjust the sparks. | [Flame shader](shaders/vfx/flame.frag.glsl) scrolls and warps noise. The red channel of the fire quad carries elapsed seconds so pausing the simulation freezes the flame. |
| [Smoke](particles/vfx/smoke.particle.json) | A one-time burst fills the column on load. The plume continuously emits rotating, expanding puffs. | [Smoke shader](shaders/vfx/smoke.frag.glsl) breaks up the silhouette with noise. Alpha blending lets dense puffs obscure the background. |
| [Explosion](particles/vfx/explosion.particle.json) | Four simultaneous bursts produce the flash, pressure front, fireball and fragments. Set `Timing.Loops` to `1` on all four for a single blast. | The fireball uses the smoke material with a hot-to-cool color curve. A thin [ring](shaders/vfx/shockwave.frag.glsl) expands as the sparks slow down. |
| [Lightning](particles/vfx/lightning.particle.json) | A new arc spawns every 0.18 seconds with a random red channel as its seed. Secondary particles scatter at the base. | The [arc shader](shaders/vfx/lightning.frag.glsl) pins both ends and attaches branches to the main path. The arc is flat and camera-facing. For two moving world-space endpoints, use a ribbon mesh. |

The [glow shader](shaders/vfx/glow.frag.glsl) is shared by embers, sparks and flashes. Additive blending accumulates light, so increasing the particle count also increases brightness.
