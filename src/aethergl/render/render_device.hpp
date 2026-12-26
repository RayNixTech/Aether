#pragma once

#include <aethergl/debug.hpp>
#include "renderer.hpp"
#include <aethergl/resource_manager.hpp>
#include <aethergl/shader.hpp>
#include "resource_bindings.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace aethergl {

struct DeviceToken { std::atomic<bool> active{true}; };

struct RenderDeviceOptions {
    unsigned defaultWorkerCount=0; // 0 lets RenderQueue choose automatically.
    std::uint64_t maxTargetPixels=0; // 0 means no extra limit.
    std::uint64_t maxTargetMemoryBytes=0; // 0 means no extra limit.
    bool sortOpaqueFrontToBack=true;
    CpuBackendMode cpuBackendMode=CpuBackendMode::Automatic;
    FramebufferMode framebufferMode=FramebufferMode::HDR;
    unsigned sampleCount=1;
};

struct RenderTarget {
    std::string name;
    std::shared_ptr<Framebuffer> framebuffer;
    std::shared_ptr<Image> colorImage,depthImage,stencilImage;
    std::function<void(int,int)> resizeHandler;
    void createImageViews() {
        if(!framebuffer)throw std::invalid_argument("render target needs a framebuffer");
        const ImageUsage colorUsage=ImageUsage::Sampled|ImageUsage::ColorAttachment|ImageUsage::Storage|
                                    ImageUsage::TransferSource|ImageUsage::TransferDestination;
        const ImageUsage depthUsage=ImageUsage::Sampled|ImageUsage::DepthStencilAttachment|ImageUsage::Storage|
                                    ImageUsage::TransferSource|ImageUsage::TransferDestination;
        colorImage=std::make_shared<Image>(framebuffer,ImageAspect::Color,colorUsage);
        depthImage=std::make_shared<Image>(framebuffer,ImageAspect::Depth,depthUsage);
        stencilImage=std::make_shared<Image>(framebuffer,ImageAspect::Stencil,depthUsage);
    }
    void resize(int width,int height){
        if(!framebuffer)throw std::invalid_argument("render target needs a framebuffer");
        if(resizeHandler)resizeHandler(width,height);
        else framebuffer->resize(width,height);
    }
    void validate() const {
        if(!framebuffer)throw std::invalid_argument("render target needs a framebuffer");
        framebuffer->validate();
        if(colorImage)colorImage->validate();
        if(depthImage)depthImage->validate();
        if(stencilImage)stencilImage->validate();
    }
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
    std::uint64_t targetMemoryUsageBytes() const;
    std::uint64_t peakTargetMemoryUsageBytes() const;

    ResourceManager& resources() { return resourceManager; }
    ShaderSystem& shaders() { return shaderSystem; }
    std::shared_ptr<RenderDebug> debug() const { return diagnostics; }

private:
    void resizeTarget(RenderTarget& target,int width,int height);
    void releaseTargetMemory(const std::shared_ptr<RenderTarget>& target);
    std::shared_ptr<DeviceToken> token;
    std::shared_ptr<RenderDebug> diagnostics;
    RenderDeviceOptions deviceOptions;
    ResourceManager resourceManager;
    ShaderSystem shaderSystem;
    std::unordered_map<std::string,std::shared_ptr<RenderTarget>> targets;
    mutable std::mutex targetMemoryMutex;
    std::unordered_map<const Framebuffer*,std::size_t> targetMemory;
    std::uint64_t currentTargetMemoryBytes=0,peakTargetMemoryBytes=0;
};

} // namespace aethergl
