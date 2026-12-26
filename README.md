<div align="center">
  <img src="docs/assets/AETHER.png" alt="Aether Graphics Library" width="480" />
  <h1>Aether Graphics Library</h1>
  <p>A compact C++ library for CPU-rendered graphics, physics simulation, and audio.</p>
  <p><strong>Current version: 1.3.0 · C++20 · CMake</strong></p>
</div>

## About Aether

Aether is a modular C++ library project. Its graphics module draws into software framebuffers on the CPU, while separate modules provide 2D and 3D physics and audio tools. The modules share a small math library and can be used together through one umbrella header or included individually.

The renderer does not require OpenGL, Vulkan, or Direct3D. Aether includes its own rasterizer, framebuffer, scene tools, and immediate-mode UI. Native window presentation uses Win32 on Windows and X11 on Linux when X11 development files are available. Audio playback uses WinMM on Windows and ALSA on Linux when ALSA development files are available. PNG and JPEG loading uses Windows Imaging Component on Windows and optional libpng/libjpeg support on Linux.

## Screenshots

Scenes rendered entirely on the CPU by AetherGL.

<div align="center">
  <a href="docs/assets/scene-sphere.png"><img src="docs/assets/scene-sphere.png" alt="Sphere made of thousands of small colored cubes" width="32%" /></a>
  <a href="docs/assets/scene-wave.png"><img src="docs/assets/scene-wave.png" alt="Wave surface built from a grid of cubes" width="32%" /></a>
  <a href="docs/assets/scene-tunnel.png"><img src="docs/assets/scene-tunnel.png" alt="Tunnel of rotating colored cubes" width="32%" /></a>
  <p><em>Sphere · Wave · Tunnel</em></p>
</div>

## Version 1.3.0 highlights

- Expanded CPU software-rendering tools: configurable render devices, render graphs, render queues, instanced submissions, scene serialization, and post-processing.
- Added C17 ABI support across the project: the software renderer exposes its CPU backend, AetherAL exposes audio buffers and synthesis, and AetherFL exposes 2D worlds and bodies. C and C++ remain source-compatible in the same library.
- Added native Linux windows and input through X11/XWayland, ALSA audio output, and optional PNG/JPEG decoding.
- Expanded physics with fixed-step worlds, collision broadphase, sleeping bodies, reusable buffers, object pools, joints, and 2D/3D SPH fluids.
- Expanded audio with streaming WAV voices, selectable output devices, real-time mixer controls, resampling, filters, echo, and reverb.
- Added the optional `aether::Engine` runtime and subsystem plugin workflow.



## What is included

| Module | What it provides |
| --- | --- |
| **AetherGL** | CPU software renderer, Aether shader format, configurable render devices, render graph, instanced queue submission, framebuffers, 2D/3D drawing, materials, lighting, post-processing, assets, native window support, action input mapping, scene save/load, and UI controls. |
| **AetherFL** | 2D and 3D rigid-body simulation, force and impulse control, overlap queries, springs and joints, raycasts, collision events, collision broadphase, fixed-step updates, object pooling, and SPH fluids. |
| **AetherAL** | Audio synthesis, mixing, clip editing, streaming WAV voices, selectable output devices, spatial audio, WAV input/output, resampling, filters, echo, and reverb. |
| **Aether** | Shared vectors, matrices, transforms, and the combined library header. |

The optional `aether::Engine` runtime composes these modules, configures which services are created, and runs registered custom subsystems around fixed-step physics updates. C++ subsystem plugins can be rebuilt and hot reloaded while the host stays running. Each module remains usable on its own.

### AetherGL — graphics and UI

AetherGL renders triangles and 2D primitives into a color and depth framebuffer. It includes a scene graph, cameras, render queues, materials, texture sampling, lighting, shadow maps, ambient occlusion, and tone mapping. Aether's `.ashader` format provides serializable fragment programs; C++ callbacks are also available for custom vertex and fragment shading.

The built-in UI draws panels, labels, buttons, checkboxes, sliders, and progress bars into the same framebuffer. Layouts can scale with the viewport and place controls relative to its corners or center.

### AetherFL — physics

AetherFL contains 2D and 3D worlds with forces, friction, angular motion, contacts, springs, and distance joints. Its performance features include spatial-hash collision filtering, cached spring calculations, sleeping bodies, fixed-step advancement, reusable buffers, and object pools. The fluid module provides 2D and 3D Smoothed Particle Hydrodynamics (SPH) with a reusable spatial grid.

### AetherAL — audio

AetherAL provides basic waveform and noise generation, mixing, fades, normalization, spatial panning, distance attenuation, Doppler shift, and mixer buses. Its effects include windowed-sinc resampling with anti-aliasing, low- and high-pass filters, echo, and an FDN-based reverb. WAV support reads PCM and 32-bit float data and writes PCM16.

The mixer preserves mono and stereo sources, uses preallocated buffers for real-time rendering, and passes voice controls to the audio thread through a bounded command queue. Offline audio processing does not require a playback device.

## Window and responsive UI

The native `Window` class supports resizable and borderless windows, fullscreen mode, monitor selection, keyboard and mouse input, framebuffer presentation, and render scaling. The `aether_window_demo` shows a resizable window with a 3D scene and controls that adapt to the viewport.

Native windows are supported on Windows through Win32 and on Linux through X11/XWayland. Linux window support requires the X11 development package when building Aether. The software renderer also works with an offscreen framebuffer without any native window system.

## Linux platform support

The verified Linux release target for version 1.2.0 is **Ubuntu 26.04 LTS on x86-64**. Its prebuilt shared library requires glibc 2.43 or newer and a compatible `libstdc++`. The binary was built for baseline x86-64 CPU instructions, so it does not require AVX2. Source builds on other Linux distributions may work with a C++20 compiler and the dependencies below; those distributions have not been verified for this release.

Linux native windows and keyboard/mouse input use X11. Wayland desktops can use XWayland. Audio output uses ALSA. PNG and JPEG decoding use libpng and libjpeg. These integrations are optional when building from source; the CPU renderer and offscreen output can build without them.

For all Linux integrations on Ubuntu, install the build dependencies with:

```bash
sudo apt update
sudo apt install -y cmake g++ pkg-config libasound2-dev libx11-dev libpng-dev libjpeg-dev
```

## Requirements

- **Minimum C++ standard: C++20.** The project enables it through CMake's `cxx_std_20` feature.
- **Minimum C standard: C17** for the renderer's CPU backend and C ABI.
- **CMake 3.20** or newer.
- A C17- and C++20-capable compiler, such as Visual Studio 2022, GCC, or Clang.
- On Windows, the Windows SDK is used for native windows, image loading, and WinMM audio output.
- On Linux, the optional development packages listed in [Linux platform support](#linux-platform-support) enable ALSA audio, X11 windows, and PNG/JPEG loading.

No third-party graphics, physics, or DSP framework is required.

### Minimum hardware (indicative)

- 64-bit computer with at least 2 logical CPU cores.
- 4 GB of RAM.
- No dedicated graphics card is required; AetherGL renders on the CPU.

These are only baseline requirements for trying the library, not a promise of smooth performance. AetherGL's software renderer can become slow with large framebuffers, complex scenes, or costly effects, especially on older or low-power CPUs. A modern quad-core CPU and 8 GB or more of RAM are a better starting point for larger projects. Actual performance depends on the application and its settings.

## Headers

Use the umbrella header `<aether/aether.hpp>` or include a module directly: `<aethergl/aethergl.hpp>`, `<aetherfl/physics.hpp>`, or `<aetheral/audio.hpp>`.

C17 callers can use `<aethergl/cpu.h>`, `<aetheral/c_api.h>`, or `<aetherfl/c_api.h>` for ABI-stable CPU, audio, mixer, effects, and 2D physics entry points. The C wrappers report failures through `aetheral_last_error()` or `aetherfl_last_error()`.

For the full project, visit the [Aether GitHub repository](https://github.com/RayNixTech/Aether).

## Module documentation

Each module guide explains its public API, typical workflow, and practical constraints:

- [AetherGL: graphics and UI](docs/aethergl.md)
- [AetherAL: audio](docs/aetheral.md)
- [AetherFL: physics and fluids](docs/aetherfl.md)
- [Shared math and installation](docs/math-and-installation.md)
- [Engine configuration and custom subsystems](docs/aether-engine.md)

## Repository layout

```text
src/
  aether/       Shared math and umbrella header
  aethergl/     Public compatibility headers and umbrella header
    assets/     Asset loading and resource cache
    core/       Shared graphics types and diagnostics
    input/      Input mapping
    render/     Rasterizer, framebuffers, render queues, and render graph
    scene/      Scene graph and scene serialization
    shader/     Aether shader format and runtime
    ui/         Immediate-mode UI
    window/     Native window and presentation
  aetherfl/     2D/3D physics and SPH fluids
  aetheral/     Audio synthesis, effects, mixer, and WAV support
examples/       Native C++ demonstrations
docs/assets/    Project logo
```

## Project status

The CMake project version is **1.3.0**. Native window presentation targets Windows through Win32 and Linux through X11; live audio targets Windows through WinMM and Linux through ALSA when available. The project is distributed under the Mozilla Public License 2.0; see [LICENSE](LICENSE).

Source repository: [github.com/RayNixTech/Aether](https://github.com/RayNixTech/Aether).
