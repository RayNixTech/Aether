# Aether Engine

`aether::Engine` is an optional runtime layer over Aether's independent modules. It lets an application select the built-in subsystems, configure their starting values, and register application-owned subsystems. You can still use AetherGL, AetherAL, and AetherFL directly without an `Engine`.

## Configure built-in subsystems

```cpp
#include <aether/aether.hpp>

aether::EngineConfig config;
config.graphics = true;
config.audio = true;
config.physics2D = true;
config.physics3D = false;
config.audioSampleRate = 48000;
config.maxAudioVoices = 512;
config.startAudioOutput = false; // Keep playback opt-in.
config.graphicsOptions.defaultWorkerCount = 0; // 0 selects AetherGL's automatic worker count.
config.graphicsOptions.maxTargetPixels = 3840ull * 2160ull;
config.graphicsOptions.sortOpaqueFrontToBack = true;
config.audioOutput.deviceName = "default";
config.audioOutput.bufferFrames = 512;
config.audioOutput.latencyMs = 100;
config.physicsFixedStep = 1.0f / 120.0f;
config.physicsMaxCatchUpSteps = 8;
config.gravity2D = {0, -9.81f};

aether::Engine engine(config);
engine.initialize();

auto target = engine.graphics()->createTarget("main", 1280, 720);
auto renderer = engine.createRenderer("main");
engine.update(1.0f / 60.0f);
```

The engine creates only enabled services. `EngineServices` exposes nullable pointers for graphics, audio, and both physics worlds. An application can create render targets, materials, scenes, voices, bodies, and pipeline passes through the underlying module APIs.

`graphicsOptions` is passed to AetherGL's `RenderDevice`: it sets the default worker count, maximum pixels for targets created by the device, and opaque draw sorting. `audioOutput` is passed to AetherAL's `Mixer` to choose an output device and configure its buffering. Query available audio ids with `aetheral::enumerateOutputDevices()` before selecting a non-default device.

`Engine::update(deltaTime)` runs custom systems registered for `BeforePhysics`, advances enabled physics worlds using their configured fixed timestep, then runs `AfterPhysics` systems. Audio playback is not started unless `startAudioOutput` is enabled. Configuration can be replaced with `configure()` while stopped.

## Add and remove subsystems

Custom systems implement `EngineSubsystem`. They can be registered before or after initialization. A newly registered system is initialized immediately when the engine is running; removing a live system calls its shutdown hook. Shutdown runs in reverse registration order.

```cpp
class Gameplay final : public aether::EngineSubsystem {
public:
    std::string_view name() const noexcept override { return "gameplay"; }
    aether::EngineStage stage() const noexcept override {
        return aether::EngineStage::BeforePhysics;
    }
    void update(float dt, aether::EngineServices& services) override {
        if (services.physics2D) {
            // Apply forces or update gameplay state here.
        }
    }
};

engine.addSubsystem(std::make_unique<Gameplay>());
```

Subsystem names must be unique. `subsystemNames()` lists enabled built-ins followed by registered custom systems. `graphics()`, `audio()`, `physics2D()`, `physics3D()`, and `services()` expose the active runtime services.

Do not add/remove subsystems or manually reload plugins from inside an `initialize` or `update` callback. These operations are rejected while Aether is iterating lifecycle callbacks, which prevents invalidating its subsystem list mid-frame. Calling `Engine::shutdown()` from an update callback is deferred until the current update phase returns.

## Hot reload C++ subsystem plugins

Editing a normal C++ file does not change code already compiled into a running process. For live code replacement, build the code you want to edit as a separate shared plugin. Aether watches the plugin DLL/SO timestamp during `Engine::update()` and reloads a changed binary at the next hot-reload check. The host process stays running. A failed replacement leaves the old subsystem active; `hotReloadError()` exposes the last error. Set `hotReloadPlugins=false` to turn automatic checks off, or call `reloadChangedPlugins()` manually.

```cpp
class MyPlugin final : public aether::EngineSubsystem {
public:
    std::string_view name() const noexcept override { return "my_plugin"; }
    void update(float dt, aether::EngineServices&) override { /* live code */ }
};

AETHER_DEFINE_SUBSYSTEM_PLUGIN(MyPlugin)
```

In a CMake project that has found Aether, create the plugin with `aether_add_plugin(my_plugin my_plugin.cpp)`. Pass its built DLL/SO path to `engine.loadPlugin(path)`. The optional `aether_clock_plugin` target demonstrates this setup. Rebuild that target after editing its source; the running engine detects the new binary and swaps the subsystem without restarting the host. Build plugins with the same compiler, architecture, runtime library, and Aether interface version as the host. Changes to Aether's own binary ABI still require rebuilding the host.

## Example

Build and run `aether_engine_demo` for a small offscreen render and physics update loop using the engine layer.
