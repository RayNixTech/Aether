# Shared Math and Installation

This page covers the `aether` math types used by the graphics, audio, and physics modules, and how to consume the installed CMake package.

## Shared math

Include `<aether/math.hpp>` for `Vec2`, `Vec3`, `Vec4`, `Mat3`, and `Mat4`. The vector types provide basic arithmetic; free functions include `dot`, `cross` (for 3D vectors), `length`, `normalized`, and `clamp`. A zero-length vector normalizes to a zero vector.

`Mat4` stores 16 floats in column-major order; access through `at(row, column)` hides the storage index. Helpers provide identity, translation, scaling, axis rotations, perspective and orthographic projections, `lookAt`, matrix multiplication, and `transformPoint`. Angles are in radians. Invalid projection or view inputs throw `std::invalid_argument`; `inverseTranspose3x3` also rejects singular normal transforms.

## Build and install

Requirements are CMake 3.20 or newer, a C17 compiler, and a C++20 compiler. The C compiler builds AetherGL's native CPU backend and C ABI; the project builds one library target containing all modules:

```sh
cmake -S . -B build -DAETHER_BUILD_EXAMPLES=OFF
cmake --build build --config Release
cmake --install build --prefix install
```

The library is static unless `BUILD_SHARED_LIBS=ON` is set. Examples are enabled by default. Windows links the platform libraries for native windows, image decoding, and WinMM output. Linux can enable ALSA output, X11 windows, and PNG/JPEG decoding when their development packages are present. These platform integrations are optional; no third-party graphics, physics, or DSP framework is required.

## Linux support in 1.2.0

The officially verified Linux target is Ubuntu 26.04 LTS on x86-64, built with GCC 15.2. The prebuilt shared library needs glibc 2.43 or newer and a compatible `libstdc++`. It uses baseline x86-64 instructions outside the separately compiled runtime-dispatched AVX2 backend; AVX2 is optional. Other distributions can be built from source when they provide CMake 3.20 or newer, C17 and C++20 compilers, and the optional development packages; they have not been verified for this release.

Install the full set of optional integrations on Ubuntu with:

```sh
sudo apt update
sudo apt install -y cmake g++ pkg-config libasound2-dev libx11-dev libpng-dev libjpeg-dev
```

Then build a Release library and install it. Runtime CPU detection chooses AVX2 when supported and otherwise uses the scalar backend; `AETHER_PORTABLE_RELEASE` is no longer needed:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=ON -DAETHER_BUILD_EXAMPLES=OFF
cmake --build build --parallel
cmake --install build --prefix install
```

X11 provides native windows and keyboard/mouse input; XWayland allows these windows to run in a Wayland session. ALSA provides audio output. libpng and libjpeg enable PNG and JPEG assets. If an optional development package is missing, CMake disables that integration and still builds the remaining library.

## Tests

Enable the built-in test executable with `AETHER_BUILD_TESTS` and run it through CTest:

```sh
cmake -S . -B build -DAETHER_BUILD_TESTS=ON
cmake --build build --config Debug --target aether_core_tests
ctest --test-dir build -C Debug --output-on-failure
```

In another CMake project, after installation:

```cmake
find_package(Aether CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE Aether::Aether)
```

Use the umbrella header `<aether/aether.hpp>` or module headers `<aethergl/aethergl.hpp>`, `<aetheral/audio.hpp>`, and `<aetherfl/physics.hpp>`. The full library target includes every module, so linking one target is sufficient.

The installed `<aethergl/cpu.h>` exposes the C17 CPU backend ABI independently from the C++ API. It provides runtime AVX2 capability and ABI-version queries, pixel/floating-point fill routines, and a reusable worker scheduler. Worker callbacks may execute concurrently, must be thread-safe, and must not unwind through the C ABI; nested scheduler calls execute serially. Consumers can call these functions from C, C++ with `extern "C"` handled by the header, or an FFI such as Python `ctypes` when using a shared library. `aether_cpu_backend_abi_version()` lets bindings check ABI compatibility.
