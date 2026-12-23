# Shared Math and Installation

This page covers the `aether` math types used by the graphics, audio, and physics modules, and how to consume the installed CMake package.

## Shared math

Include `<aether/math.hpp>` for `Vec2`, `Vec3`, `Vec4`, `Mat3`, and `Mat4`. The vector types provide basic arithmetic; free functions include `dot`, `cross` (for 3D vectors), `length`, `normalized`, and `clamp`. A zero-length vector normalizes to a zero vector.

`Mat4` stores 16 floats in column-major order; access through `at(row, column)` hides the storage index. Helpers provide identity, translation, scaling, axis rotations, perspective and orthographic projections, `lookAt`, matrix multiplication, and `transformPoint`. Angles are in radians. Invalid projection or view inputs throw `std::invalid_argument`; `inverseTranspose3x3` also rejects singular normal transforms.

## Build and install

Requirements are CMake 3.20 or newer and a C++20 compiler. The project builds one library target containing all modules:

```sh
cmake -S . -B build -DAETHER_BUILD_EXAMPLES=OFF
cmake --build build --config Release
cmake --install build --prefix install
```

The library is static unless `BUILD_SHARED_LIBS=ON` is set. Examples are enabled by default. Windows links the platform libraries for native windows, image decoding, and WinMM output. Linux can enable ALSA output when ALSA development files are present. No third-party graphics, physics, or DSP framework is required.

In another CMake project, after installation:

```cmake
find_package(Aether CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE Aether::Aether)
```

Use the umbrella header `<aether/aether.hpp>` or module headers `<aethergl/aethergl.hpp>`, `<aetheral/audio.hpp>`, and `<aetherfl/physics.hpp>`. The full library target includes every module, so linking one target is sufficient.

