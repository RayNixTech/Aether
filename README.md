<div align="center">
  <img src="docs/assets/AETHER.png" alt="Aether Graphics Library" width="480" />
  <h1>Aether Graphics Library</h1>
  <p>A compact C++ library for CPU-rendered graphics, physics simulation, and audio.</p>
  <p><strong>Current version: 1.0.0 · C++20 · CMake</strong></p>
</div>

## About Aether

Aether is a modular C++ library project. Its graphics module draws into software framebuffers on the CPU, while separate modules provide 2D and 3D physics and audio tools. The modules share a small math library and can be used together through one umbrella header or included individually.

The renderer does not require OpenGL, Vulkan, or Direct3D. Aether includes its own rasterizer, framebuffer, scene tools, and immediate-mode UI. Native window presentation is currently implemented with Win32 on Windows. Audio playback uses WinMM on Windows and ALSA on Linux when ALSA development files are available.

## What is included

| Module | What it provides |
| --- | --- |
| **AetherGL** | CPU software renderer, framebuffers, 2D drawing, 3D scenes, materials, lighting, post-processing, assets, native window support, and UI controls. |
| **AetherFL** | 2D and 3D rigid-body simulation, springs and joints, collision broadphase, fixed-step updates, object pooling, and SPH fluids. |
| **AetherAL** | Audio synthesis, stereo mixing, spatial audio, WAV input/output, resampling, filters, echo, and reverb. |
| **Aether** | Shared vectors, matrices, transforms, and the combined library header. |

### AetherGL — graphics and UI

AetherGL renders triangles and 2D primitives into a color and depth framebuffer. It includes a scene graph, cameras, render queues, materials, texture sampling, lighting, shadow maps, ambient occlusion, and tone mapping. C++ callbacks can be used for vertex and fragment shading.

The built-in UI draws panels, labels, buttons, checkboxes, sliders, and progress bars into the same framebuffer. Layouts can scale with the viewport and place controls relative to its corners or center.

### AetherFL — physics

AetherFL contains 2D and 3D worlds with forces, friction, angular motion, contacts, springs, and distance joints. Its performance features include spatial-hash collision filtering, cached spring calculations, sleeping bodies, fixed-step advancement, reusable buffers, and object pools. The fluid module provides 2D and 3D Smoothed Particle Hydrodynamics (SPH) with a reusable spatial grid.

### AetherAL — audio

AetherAL provides basic waveform and noise generation, mixing, fades, normalization, spatial panning, distance attenuation, Doppler shift, and mixer buses. Its effects include windowed-sinc resampling with anti-aliasing, low- and high-pass filters, echo, and an FDN-based reverb. WAV support reads PCM and 32-bit float data and writes PCM16.

The mixer preserves mono and stereo sources, uses preallocated buffers for real-time rendering, and passes voice controls to the audio thread through a bounded command queue. Offline audio processing does not require a playback device.

## Window and responsive UI

The native `Window` class supports resizable and borderless windows, fullscreen mode, monitor selection, keyboard and mouse input, framebuffer presentation, and render scaling. The `aether_window_demo` shows a resizable window with a 3D scene and controls that adapt to the viewport.

Native window creation is currently Windows-only. The software renderer itself works with an offscreen framebuffer and does not require a native window. Linux native window presentation is not implemented yet.

## Requirements

- **Minimum C++ standard: C++20.** The project enables it through CMake's `cxx_std_20` feature.
- **CMake 3.20** or newer.
- A C++20-capable compiler, such as Visual Studio 2022, GCC, or Clang.
- On Windows, the Windows SDK is used for native windows, image loading, and WinMM audio output.
- On Linux, ALSA development headers and libraries enable native audio output. Without them, the library can still build, and offline audio processing remains available.

No third-party graphics, physics, or DSP framework is required.

## Headers

Use the umbrella header `<aether/aether.hpp>` or include a module directly: `<aethergl/aethergl.hpp>`, `<aetherfl/physics.hpp>`, or `<aetheral/audio.hpp>`.

For the full project, visit the [Aether GitHub repository](https://github.com/RayNixTech/Aether).

## Included examples

| Program | Contents |
| --- | --- |
| `aether_demo` | Offscreen 3D rendering, a short physics simulation, and WAV generation. |
| `aether_2d_demo` | 2D drawing, animation, and interactive controls. |
| `aether_3d_demo` | 3D materials, lighting, wireframe rendering, and ambient occlusion. |
| `aether_benchmark_demo` | Adjustable rendering load, worker count, and diagnostics. |
| `aether_window_demo` | Resizable native window, 3D scene, responsive UI, and fullscreen controls. |

The windowed examples need the Windows native window backend. The offscreen demo does not open a window.

## Module documentation

Each module guide explains its public API, typical workflow, and practical constraints:

- [AetherGL: graphics and UI](docs/aethergl.md)
- [AetherAL: audio](docs/aetheral.md)
- [AetherFL: physics and fluids](docs/aetherfl.md)
- [Shared math and installation](docs/math-and-installation.md)

## Repository layout

```text
src/
  aether/       Shared math and umbrella header
  aethergl/     CPU renderer, assets, scene, window, and UI
  aetherfl/     2D/3D physics and SPH fluids
  aetheral/     Audio synthesis, effects, mixer, and WAV support
examples/       Native C++ demonstrations
docs/assets/    Project logo
```

## Project status

The CMake project version is **1.0.0**. Native window presentation currently targets Windows; live audio targets Windows through WinMM and Linux through ALSA when ALSA development files are available. The project is distributed under the Mozilla Public License 2.0; see [LICENSE](LICENSE).

Source repository: [github.com/RayNixTech/Aether](https://github.com/RayNixTech/Aether).
