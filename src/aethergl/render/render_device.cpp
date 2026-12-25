#include "render_device.hpp"

#include <cstdint>
#include <stdexcept>
#include <thread>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace aethergl {
namespace {
Framebuffer& requireFramebuffer(const std::shared_ptr<Framebuffer>& framebuffer) {
    if(!framebuffer)throw std::invalid_argument("renderer needs a live render target");
    return *framebuffer;
}

std::uint64_t physicalMemoryBytes() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength=sizeof(status);
    return GlobalMemoryStatusEx(&status)?status.ullTotalPhys:0;
#elif defined(__unix__) || defined(__APPLE__)
    const long pages=sysconf(_SC_PHYS_PAGES);
    const long pageSize=sysconf(_SC_PAGE_SIZE);
    if(pages<=0||pageSize<=0)return 0;
    return static_cast<std::uint64_t>(pages)*static_cast<std::uint64_t>(pageSize);
#else
    return 0;
#endif
}
}

Renderer::Renderer(Framebuffer& target)
    :framebuffer(target),diagnostics(std::make_shared<RenderDebug>()){}
Renderer::Renderer(Framebuffer& target,std::shared_ptr<RenderDebug> debug,
                   std::shared_ptr<DeviceToken> token)
    :framebuffer(target),diagnostics(debug?std::move(debug):std::make_shared<RenderDebug>()),
     deviceToken(std::move(token)){}
Renderer::Renderer(std::shared_ptr<Framebuffer> target,std::shared_ptr<RenderDebug> debug,
                   std::shared_ptr<DeviceToken> token)
    :targetOwner(std::move(target)),framebuffer(requireFramebuffer(targetOwner)),
     diagnostics(debug?std::move(debug):std::make_shared<RenderDebug>()),deviceToken(std::move(token)){}
void Renderer::ensureActive() const {
    if(deviceToken&&!deviceToken->active.load())throw std::runtime_error("render device has been shut down");
}

RenderDevice::RenderDevice(RenderDeviceOptions options)
    :token(std::make_shared<DeviceToken>()),diagnostics(std::make_shared<RenderDebug>()),
     deviceOptions(options),resourceManager(diagnostics) {
    if(deviceOptions.defaultWorkerCount>16)throw std::invalid_argument("render device worker count cannot exceed 16");
    diagnostics->info("device","CPU render device initialized");
    constexpr std::uint64_t minimumMemory=4ull*1024ull*1024ull*1024ull;
    const unsigned int logicalCores=std::thread::hardware_concurrency();
    const std::uint64_t memory=physicalMemoryBytes();
    const bool belowMinimum=sizeof(void*)<8||(logicalCores>0&&logicalCores<2)||(memory>0&&memory<minimumMemory);
    if(belowMinimum) {
        std::string details="Aether's indicative minimum is a 64-bit process, 2 logical CPU cores, and 4 GB RAM";
        if(sizeof(void*)<8)details+="; this process is not 64-bit";
        if(logicalCores>0&&logicalCores<2)details+="; detected "+std::to_string(logicalCores)+" logical CPU core(s)";
        if(memory>0&&memory<minimumMemory)details+="; detected "+std::to_string(memory/(1024ull*1024ull))+" MB RAM";
        details+=". Aether may fail to run or perform very poorly.";
        diagnostics->error("hardware",std::move(details));
    } else {
        diagnostics->warning("hardware",
            "Minimum hardware is indicative: 64-bit system, 2 logical CPU cores, and 4 GB RAM; "
            "no dedicated GPU is required. Meeting these minimums does not guarantee good performance. "
            "Large framebuffers, complex scenes, and effects may run slowly, especially on older or low-power CPUs.");
    }
}
RenderDevice::~RenderDevice(){shutdown();}
bool RenderDevice::active() const{return token->active.load();}
void RenderDevice::shutdown() {
    if(!token->active.exchange(false))return;
    resourceManager.clear();shaderSystem.clear();targets.clear();
    diagnostics->info("device","CPU render device shut down");
}
std::shared_ptr<RenderTarget> RenderDevice::createTarget(std::string name,int width,int height) {
    if(!active())throw std::runtime_error("cannot create a render target on a shut down device");
    if(name.empty())throw std::invalid_argument("render target name cannot be empty");
    if(targets.find(name)!=targets.end())throw std::invalid_argument("render target already exists: "+name);
    if(width>0&&height>0&&deviceOptions.maxTargetPixels&&
       static_cast<std::uint64_t>(width)*static_cast<std::uint64_t>(height)>deviceOptions.maxTargetPixels)
        throw std::length_error("render target exceeds the configured pixel limit");
    try {
        auto created=std::make_shared<RenderTarget>();
        created->name=std::move(name);
        created->framebuffer=std::make_shared<Framebuffer>(width,height,deviceOptions.framebufferMode);
        targets.emplace(created->name,created);
        diagnostics->info("target","created "+created->name+" ("+std::to_string(width)+"x"+std::to_string(height)+")");
        return created;
    } catch(const std::exception& error) {
        diagnostics->error("target",error.what());
        throw;
    }
}
std::shared_ptr<RenderTarget> RenderDevice::target(const std::string& name) const {
    const auto it=targets.find(name);return it==targets.end()?nullptr:it->second;
}
bool RenderDevice::destroyTarget(const std::string& name) {
    if(!active())return false;
    const auto erased=targets.erase(name);
    if(erased)diagnostics->info("target","destroyed "+name);
    return erased!=0;
}
Renderer RenderDevice::createRenderer(const std::string& targetName) {
    if(!active())throw std::runtime_error("cannot create a renderer on a shut down device");
    auto found=target(targetName);
    if(!found) {
        diagnostics->error("target","render target not found: "+targetName);
        throw std::out_of_range("render target not found: "+targetName);
    }
    return createRenderer(found);
}
Renderer RenderDevice::createRenderer(const std::shared_ptr<RenderTarget>& found) {
    if(!active())throw std::runtime_error("cannot create a renderer on a shut down device");
    if(!found||!found->framebuffer)throw std::invalid_argument("renderer needs a live render target");
    Renderer renderer(found->framebuffer,diagnostics,token);
    renderer.workerCount=deviceOptions.defaultWorkerCount;
    renderer.sortOpaqueFrontToBack=deviceOptions.sortOpaqueFrontToBack;
    return renderer;
}

} // namespace aethergl
