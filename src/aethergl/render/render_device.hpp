#pragma once

#include <aethergl/debug.hpp>
#include "renderer.hpp"
#include <aethergl/resource_manager.hpp>
#include <aethergl/shader.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

namespace aethergl {

struct DeviceToken { std::atomic<bool> active{true}; };

struct RenderDeviceOptions {
    unsigned defaultWorkerCount=0; // 0 lets RenderQueue choose automatically.
    std::uint64_t maxTargetPixels=0; // 0 means no extra limit.
    bool sortOpaqueFrontToBack=true;
    FramebufferMode framebufferMode=FramebufferMode::HDR;
};

struct RenderTarget {
    std::string name;
    std::shared_ptr<Framebuffer> framebuffer;
    void resize(int width,int height){framebuffer->resize(width,height);}
    void validate() const{framebuffer->validate();}
};

class RenderDevice {
public:
    explicit RenderDevice(RenderDeviceOptions options={});
    ~RenderDevice();
    RenderDevice(const RenderDevice&)=delete;
    RenderDevice& operator=(const RenderDevice&)=delete;

    bool active() const;
    void shutdown();
    std::shared_ptr<RenderTarget> createTarget(std::string name,int width,int height);
    std::shared_ptr<RenderTarget> target(const std::string& name) const;
    bool destroyTarget(const std::string& name);
    Renderer createRenderer(const std::string& targetName);
    Renderer createRenderer(const std::shared_ptr<RenderTarget>& target);
    const RenderDeviceOptions& options()const noexcept{return deviceOptions;}

    ResourceManager& resources() { return resourceManager; }
    ShaderSystem& shaders() { return shaderSystem; }
    std::shared_ptr<RenderDebug> debug() const { return diagnostics; }

private:
    std::shared_ptr<DeviceToken> token;
    std::shared_ptr<RenderDebug> diagnostics;
    RenderDeviceOptions deviceOptions;
    ResourceManager resourceManager;
    ShaderSystem shaderSystem;
    std::unordered_map<std::string,std::shared_ptr<RenderTarget>> targets;
};

} // namespace aethergl
