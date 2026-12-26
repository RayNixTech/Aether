# Changelog

## 1.2.0 — 2026-12-25

This is the source release for Aether 1.2.0 under the Mozilla Public License 2.0.

### Highlights

- Expanded the CPU software renderer with configurable render devices, render graphs, render queues, instanced submissions, scene serialization, and post-processing.
- Added the C17 CPU backend with runtime AVX2 dispatch, a scalar fallback, flat-triangle rasterization, SIMD framebuffer clears, a persistent worker scheduler, and an installable C ABI.
- Release builds use baseline instructions outside the separately compiled AVX2 backend; `AETHER_PORTABLE_RELEASE` is retained as a deprecated compatibility option.
- Added native Linux windows and input through X11/XWayland, ALSA playback, and optional libpng/libjpeg asset decoding.
- Expanded AetherFL with fixed-step simulation, collision broadphase, sleeping bodies, reusable buffers, object pools, joints, and 2D/3D SPH fluids.
- Expanded AetherAL with streaming WAV voices, selectable output devices, real-time mixer controls, resampling, filters, echo, and reverb.
- Added the optional `aether::Engine` runtime and subsystem plugin workflow.
- Added installed CMake package support through `find_package(Aether CONFIG REQUIRED)` and the `Aether::Aether` target.

### Linux requirements

- Verified distribution: Ubuntu 26.04 LTS, x86-64.
- Source build: CMake 3.20 or newer, a C17 compiler, and a C++20 compiler. The verified build used GCC 15.2.
- Full native integrations: ALSA, X11, libpng, and libjpeg development packages. CMake treats these integrations as optional.
- Prebuilt Linux library runtime: glibc 2.43 or newer and a compatible `libstdc++`.
- The prebuilt library uses baseline x86-64 instructions and does not require AVX2.
- Indicative minimum hardware: 64-bit CPU, 2 logical cores, and 4 GB RAM. AetherGL renders on the CPU and does not require a dedicated GPU.

See [README.md](README.md) and [docs/math-and-installation.md](docs/math-and-installation.md) for build instructions and platform details.
