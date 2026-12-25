#pragma once

#include "../aetherfl/physics.hpp"
#include "../aetheral/audio.hpp"
#include "../aethergl/render_device.hpp"

#include <cstddef>
#include <memory>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace aether {

struct EngineConfig {
    bool graphics=true;
    bool audio=false;
    bool physics2D=false;
    bool physics3D=false;
    bool startAudioOutput=false;
    bool hotReloadPlugins=true;
    aethergl::RenderDeviceOptions graphicsOptions{};
    aetheral::AudioOutputOptions audioOutput{};
    int audioSampleRate=44100;
    std::size_t maxAudioVoices=256;
    float physicsFixedStep=1.0f/60.0f;
    float physicsMaxFrameDelta=0.25f;
    float hotReloadInterval=0.25f;
    int physicsMaxCatchUpSteps=8;
    Vec2 gravity2D{0,-9.81f};
    Vec3 gravity3D{0,-9.81f,0};
};

struct EngineServices {
    aethergl::RenderDevice* graphics=nullptr;
    aetheral::Mixer* audio=nullptr;
    aetherfl::World2D* physics2D=nullptr;
    aetherfl::World3D* physics3D=nullptr;
};

enum class EngineStage { BeforePhysics, AfterPhysics };

class EngineSubsystem {
public:
    virtual ~EngineSubsystem()=default;
    virtual std::string_view name() const noexcept=0;
    virtual EngineStage stage() const noexcept{return EngineStage::AfterPhysics;}
    virtual void initialize(EngineServices&) {}
    virtual void update(float deltaTime,EngineServices&)=0;
    virtual void shutdown(EngineServices&) noexcept {}
};

class Engine {
public:
    explicit Engine(EngineConfig config={});
    ~Engine();
    Engine(const Engine&)=delete;
    Engine& operator=(const Engine&)=delete;

    const EngineConfig& config() const noexcept{return settings;}
    void configure(EngineConfig config);
    void addSubsystem(std::unique_ptr<EngineSubsystem> subsystem);
    bool removeSubsystem(std::string_view name);
    void loadPlugin(const std::filesystem::path& libraryPath);
    std::size_t reloadChangedPlugins();
    const std::string& hotReloadError()const noexcept{return reloadError;}
    std::vector<std::string> subsystemNames() const;

    void initialize();
    void update(float deltaTime);
    void shutdown() noexcept;
    bool initialized() const noexcept{return running;}

    EngineServices& services() noexcept{return runtime;}
    const EngineServices& services() const noexcept{return runtime;}
    aethergl::RenderDevice* graphics() noexcept{return runtime.graphics;}
    aethergl::Renderer createRenderer(const std::string& targetName) const;
    aetheral::Mixer* audio() noexcept{return runtime.audio;}
    aetherfl::World2D* physics2D() noexcept{return runtime.physics2D;}
    aetherfl::World3D* physics3D() noexcept{return runtime.physics3D;}

private:
    struct Entry { std::unique_ptr<EngineSubsystem> subsystem;bool initialized=false; };
    EngineConfig settings;
    EngineServices runtime;
    std::unique_ptr<aethergl::RenderDevice> graphicsOwner;
    std::unique_ptr<aetheral::Mixer> audioOwner;
    std::unique_ptr<aetherfl::World2D> physics2DOwner;
    std::unique_ptr<aetherfl::World3D> physics3DOwner;
    std::vector<Entry> systems;
    float hotReloadElapsed=0;
    std::string reloadError;
    bool running=false,updating=false,shutdownRequested=false;
    static void validate(const EngineConfig& config);
};

} // namespace aether

#if defined(_WIN32)
#define AETHER_PLUGIN_EXPORT __declspec(dllexport)
#else
#define AETHER_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#define AETHER_DEFINE_SUBSYSTEM_PLUGIN(SubsystemType) \
    extern "C" AETHER_PLUGIN_EXPORT ::aether::EngineSubsystem* aether_create_subsystem() { return new SubsystemType(); } \
    extern "C" AETHER_PLUGIN_EXPORT void aether_destroy_subsystem(::aether::EngineSubsystem* value) { delete value; }
