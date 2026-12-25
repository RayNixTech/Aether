#include "engine.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace aether {
namespace {
using CreateSubsystem=EngineSubsystem*(*)();
using DestroySubsystem=void(*)(EngineSubsystem*);
std::atomic<unsigned long long> shadowSequence{0};

class PluginSubsystem final:public EngineSubsystem {
public:
    static std::unique_ptr<PluginSubsystem> open(const std::filesystem::path& input) {
        std::error_code error;
        const auto source=std::filesystem::weakly_canonical(input,error);
        if(error||!std::filesystem::is_regular_file(source))
            throw std::runtime_error("subsystem plugin does not exist: "+input.string());
        const auto modified=std::filesystem::last_write_time(source,error);
        if(error)throw std::runtime_error("cannot read plugin timestamp: "+source.string());
        const auto sequence=shadowSequence.fetch_add(1,std::memory_order_relaxed);
        const auto shadow=source.parent_path()/(source.stem().string()+".aether-hot-"+
            std::to_string(sequence)+source.extension().string());
        std::filesystem::copy_file(source,shadow,std::filesystem::copy_options::overwrite_existing,error);
        if(error)throw std::runtime_error("cannot create hot reload copy: "+error.message());
        if(std::filesystem::last_write_time(source,error)!=modified||error) {
            std::filesystem::remove(shadow,error);
            throw std::runtime_error("plugin changed while it was being copied");
        }
#ifdef _WIN32
        HMODULE module=LoadLibraryW(shadow.c_str());
        if(!module){std::filesystem::remove(shadow,error);throw std::runtime_error("LoadLibraryW failed for subsystem plugin: "+source.string());}
        auto create=reinterpret_cast<CreateSubsystem>(GetProcAddress(module,"aether_create_subsystem"));
        auto destroy=reinterpret_cast<DestroySubsystem>(GetProcAddress(module,"aether_destroy_subsystem"));
#else
        void* module=dlopen(shadow.c_str(),RTLD_NOW|RTLD_LOCAL);
        if(!module){const char* reason=dlerror();std::filesystem::remove(shadow,error);throw std::runtime_error("dlopen failed for subsystem plugin: "+std::string(reason?reason:"unknown error"));}
        auto create=reinterpret_cast<CreateSubsystem>(dlsym(module,"aether_create_subsystem"));
        auto destroy=reinterpret_cast<DestroySubsystem>(dlsym(module,"aether_destroy_subsystem"));
#endif
        if(!create||!destroy) {
#ifdef _WIN32
            FreeLibrary(module);
#else
            dlclose(module);
#endif
            std::filesystem::remove(shadow,error);
            throw std::runtime_error("plugin must export aether_create_subsystem and aether_destroy_subsystem");
        }
        EngineSubsystem* instance=nullptr;
        try {instance=create();}
        catch(...) {
#ifdef _WIN32
            FreeLibrary(module);
#else
            dlclose(module);
#endif
            std::filesystem::remove(shadow,error);throw;
        }
        if(!instance) {
#ifdef _WIN32
            FreeLibrary(module);
#else
            dlclose(module);
#endif
            std::filesystem::remove(shadow,error);
            throw std::runtime_error("subsystem plugin factory returned null");
        }
        return std::unique_ptr<PluginSubsystem>(new PluginSubsystem(source,shadow,modified,module,create,destroy,instance));
    }

    ~PluginSubsystem()override {
        if(instance)try {destroy(instance);}catch(...){}
#ifdef _WIN32
        if(module)FreeLibrary(static_cast<HMODULE>(module));
#else
        if(module)dlclose(module);
#endif
        std::error_code error;std::filesystem::remove(shadowPath,error);
    }
    std::string_view name()const noexcept override{return instance->name();}
    EngineStage stage()const noexcept override{return instance->stage();}
    void initialize(EngineServices& services)override{instance->initialize(services);}
    void update(float deltaTime,EngineServices& services)override{instance->update(deltaTime,services);}
    void shutdown(EngineServices& services)noexcept override{instance->shutdown(services);}
    const std::filesystem::path& source()const noexcept{return sourcePath;}
    bool changed()const {
        std::error_code error;const auto current=std::filesystem::last_write_time(sourcePath,error);
        return !error&&current!=sourceTime;
    }
private:
    std::filesystem::path sourcePath,shadowPath;
    std::filesystem::file_time_type sourceTime;
    void* module=nullptr;
    DestroySubsystem destroy=nullptr;
    EngineSubsystem* instance=nullptr;
    PluginSubsystem(std::filesystem::path source,std::filesystem::path shadow,
                    std::filesystem::file_time_type modified,void* handle,
                    CreateSubsystem,DestroySubsystem destroyFn,EngineSubsystem* value)
        :sourcePath(std::move(source)),shadowPath(std::move(shadow)),sourceTime(modified),
         module(handle),destroy(destroyFn),instance(value){}
};
}

Engine::Engine(EngineConfig config):settings(std::move(config)){validate(settings);}
Engine::~Engine(){shutdown();}

void Engine::validate(const EngineConfig& config) {
    if(config.audioSampleRate<8000||config.audioSampleRate>384000||config.maxAudioVoices==0||
       !std::isfinite(config.physicsFixedStep)||config.physicsFixedStep<=0||
       !std::isfinite(config.physicsMaxFrameDelta)||config.physicsMaxFrameDelta<=0||
       !std::isfinite(config.hotReloadInterval)||config.hotReloadInterval<=0||
       config.physicsMaxCatchUpSteps<=0||
       !std::isfinite(config.gravity2D.x)||!std::isfinite(config.gravity2D.y)||
       !std::isfinite(config.gravity3D.x)||!std::isfinite(config.gravity3D.y)||!std::isfinite(config.gravity3D.z))
        throw std::invalid_argument("invalid Aether engine configuration");
    if(config.startAudioOutput&&!config.audio)
        throw std::invalid_argument("audio output cannot start while the audio subsystem is disabled");
}

void Engine::configure(EngineConfig config) {
    if(running||updating)throw std::logic_error("stop the Aether engine before changing its configuration");
    validate(config);settings=std::move(config);
}

void Engine::addSubsystem(std::unique_ptr<EngineSubsystem> subsystem) {
    if(updating)throw std::logic_error("cannot change engine subsystems during an engine lifecycle callback");
    if(!subsystem)throw std::invalid_argument("cannot register a null subsystem");
    const std::string_view subsystemName=subsystem->name();
    if(subsystemName.empty())throw std::invalid_argument("subsystem name cannot be empty");
    if(subsystemName=="graphics"||subsystemName=="audio"||subsystemName=="physics2d"||subsystemName=="physics3d")
        throw std::invalid_argument("subsystem name is reserved by Aether");
    for(const Entry& entry:systems)if(entry.subsystem->name()==subsystemName)
        throw std::invalid_argument("subsystem name is already registered: "+std::string(subsystemName));
    systems.push_back({std::move(subsystem),false});
    Entry& added=systems.back();
    if(running) {
        added.initialized=true;
        try {added.subsystem->initialize(runtime);}
        catch(...) {added.subsystem->shutdown(runtime);systems.pop_back();throw;}
    }
}

bool Engine::removeSubsystem(std::string_view name) {
    if(updating)throw std::logic_error("cannot change engine subsystems during an engine lifecycle callback");
    const auto found=std::find_if(systems.begin(),systems.end(),[&](const Entry& entry){return entry.subsystem->name()==name;});
    if(found==systems.end())return false;
    if(found->initialized)found->subsystem->shutdown(runtime);
    systems.erase(found);return true;
}

void Engine::loadPlugin(const std::filesystem::path& libraryPath) {
    auto plugin=PluginSubsystem::open(libraryPath);
    addSubsystem(std::move(plugin));
}

std::size_t Engine::reloadChangedPlugins() {
    if(updating)throw std::logic_error("cannot reload plugins during an engine lifecycle callback");
    updating=true;
    struct ReloadScope {
        bool& active;bool& shutdownRequested;Engine* engine;
        ~ReloadScope(){active=false;if(shutdownRequested)engine->shutdown();}
    } scope{updating,shutdownRequested,this};
    std::size_t reloaded=0;reloadError.clear();
    for(std::size_t index=0;index<systems.size();++index) {
        auto* current=dynamic_cast<PluginSubsystem*>(systems[index].subsystem.get());
        if(!current||!current->changed())continue;
        try {
            auto replacement=PluginSubsystem::open(current->source());
            if(replacement->name()!=current->name())
                throw std::runtime_error("hot reloaded plugin changed its subsystem name");
            bool replacementInitialized=false;
            if(running) {
                replacementInitialized=true;
                try {replacement->initialize(runtime);}
                catch(...) {replacement->shutdown(runtime);throw;}
            }
            if(systems[index].initialized)systems[index].subsystem->shutdown(runtime);
            systems[index]={std::move(replacement),replacementInitialized};
            ++reloaded;
        } catch(const std::exception& error) {
            reloadError=error.what();
            if(runtime.graphics)runtime.graphics->debug()->warning("hot reload",reloadError);
        } catch(...) {
            reloadError="unknown subsystem plugin reload error";
            if(runtime.graphics)runtime.graphics->debug()->warning("hot reload",reloadError);
        }
    }
    return reloaded;
}

std::vector<std::string> Engine::subsystemNames() const {
    std::vector<std::string> names;names.reserve(systems.size()+4);
    if(settings.graphics)names.emplace_back("graphics");
    if(settings.audio)names.emplace_back("audio");
    if(settings.physics2D)names.emplace_back("physics2d");
    if(settings.physics3D)names.emplace_back("physics3d");
    for(const Entry& entry:systems)names.emplace_back(entry.subsystem->name());
    return names;
}

void Engine::initialize() {
    if(updating)throw std::logic_error("cannot initialize the engine during another engine lifecycle operation");
    if(running)return;
    validate(settings);
    updating=true;
    struct InitializeScope {
        bool& active;bool& shutdownRequested;Engine* engine;
        ~InitializeScope(){active=false;if(shutdownRequested)engine->shutdown();}
    } scope{updating,shutdownRequested,this};
    try {
        if(settings.graphics) {graphicsOwner=std::make_unique<aethergl::RenderDevice>(settings.graphicsOptions);runtime.graphics=graphicsOwner.get();}
        if(settings.audio) {audioOwner=std::make_unique<aetheral::Mixer>(settings.audioSampleRate,settings.maxAudioVoices,settings.audioOutput);runtime.audio=audioOwner.get();}
        if(settings.physics2D) {
            physics2DOwner=std::make_unique<aetherfl::World2D>();runtime.physics2D=physics2DOwner.get();
            runtime.physics2D->gravity=settings.gravity2D;
            runtime.physics2D->fixedTimeStep=settings.physicsFixedStep;
            runtime.physics2D->maxFrameDelta=settings.physicsMaxFrameDelta;
            runtime.physics2D->maxCatchUpSteps=settings.physicsMaxCatchUpSteps;
        }
        if(settings.physics3D) {
            physics3DOwner=std::make_unique<aetherfl::World3D>();runtime.physics3D=physics3DOwner.get();
            runtime.physics3D->gravity=settings.gravity3D;
            runtime.physics3D->fixedTimeStep=settings.physicsFixedStep;
            runtime.physics3D->maxFrameDelta=settings.physicsMaxFrameDelta;
            runtime.physics3D->maxCatchUpSteps=settings.physicsMaxCatchUpSteps;
        }
        for(Entry& entry:systems) {
            entry.initialized=true;
            entry.subsystem->initialize(runtime);
            if(shutdownRequested)return;
        }
        if(settings.startAudioOutput)runtime.audio->start();
        running=true;
    } catch(...) {
        for(auto it=systems.rbegin();it!=systems.rend();++it)if(it->initialized) {
            it->subsystem->shutdown(runtime);it->initialized=false;
        }
        shutdown();
        throw;
    }
}

void Engine::update(float deltaTime) {
    if(!running)throw std::logic_error("Aether engine is not initialized");
    if(updating)throw std::logic_error("Engine::update cannot be called recursively");
    if(!std::isfinite(deltaTime)||deltaTime<0)throw std::invalid_argument("engine delta time must be finite and non-negative");
    if(settings.hotReloadPlugins) {
        hotReloadElapsed+=deltaTime;
        if(hotReloadElapsed>=settings.hotReloadInterval) {
            hotReloadElapsed=std::fmod(hotReloadElapsed,settings.hotReloadInterval);
            reloadChangedPlugins();
        }
    }
    if(!running)return;
    updating=true;
    struct UpdateScope {
        bool& active;bool& shutdownRequested;Engine* engine;
        ~UpdateScope(){active=false;if(shutdownRequested)engine->shutdown();}
    } scope{updating,shutdownRequested,this};
    for(Entry& entry:systems)if(entry.subsystem->stage()==EngineStage::BeforePhysics) {
        entry.subsystem->update(deltaTime,runtime);
        if(shutdownRequested)return;
    }
    if(runtime.physics2D)runtime.physics2D->advance(deltaTime);
    if(shutdownRequested)return;
    if(runtime.physics3D)runtime.physics3D->advance(deltaTime);
    if(shutdownRequested)return;
    for(Entry& entry:systems)if(entry.subsystem->stage()==EngineStage::AfterPhysics) {
        entry.subsystem->update(deltaTime,runtime);
        if(shutdownRequested)return;
    }
}

void Engine::shutdown() noexcept {
    if(updating){shutdownRequested=true;return;}
    shutdownRequested=false;
    if(runtime.audio)runtime.audio->stop();
    for(auto it=systems.rbegin();it!=systems.rend();++it)if(it->initialized) {
        it->subsystem->shutdown(runtime);it->initialized=false;
    }
    runtime.physics3D=nullptr;physics3DOwner.reset();
    runtime.physics2D=nullptr;physics2DOwner.reset();
    runtime.audio=nullptr;audioOwner.reset();
    runtime.graphics=nullptr;graphicsOwner.reset();
    running=false;
}

aethergl::Renderer Engine::createRenderer(const std::string& targetName) const {
    if(!runtime.graphics)throw std::logic_error("graphics subsystem is disabled or not initialized");
    return runtime.graphics->createRenderer(targetName);
}

} // namespace aether
