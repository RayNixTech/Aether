# Contributing to Aether

Bug reports, thoughtful feature requests, documentation improvements, and code
contributions are welcome.

## Before you start

- Search existing issues and pull requests to avoid duplicates.
- For a large change, open an issue first to discuss its scope.
- Keep changes focused and follow the existing C++ and CMake style.

## Build

Aether requires CMake 3.20 or newer and a C++20 compiler. Configure and build
the library and examples with:

```sh
cmake -S . -B build -DAETHER_BUILD_EXAMPLES=ON
cmake --build build --config Release
```

On Linux, X11 windows, ALSA playback, and PNG/JPEG decoding are enabled when
their development packages are installed. They are optional; the offscreen
renderer and offline audio features can be built without them.

## Run tests

Enable the test target when configuring, then build and run CTest:

```sh
cmake -S . -B build -DAETHER_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

If you already configured the build directory, set `AETHER_BUILD_TESTS=ON`
with your CMake configuration tool before building. On single-configuration
generators, `-C Release` may be omitted.

## Pull requests

1. Create a focused branch for your change.
2. Build the project and run the relevant tests.
3. Update documentation or examples when behavior or the public API changes.
4. Open a pull request against the `1.2.0` branch and describe the change,
   motivation, and verification performed.

By submitting a contribution, you agree that it is provided under the terms
of the project's [Mozilla Public License 2.0](LICENSE).
