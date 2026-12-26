#include "render_device.hpp"
#include "../cpu/cpu_backend.h"

#include <algorithm>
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
bool cpuBackendSupportsAvx2() noexcept {
    static const bool available=aether_cpu_backend_has_avx2()!=0;
    return available;
}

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
    if(deviceOptions.cpuBackendMode!=CpuBackendMode::Automatic&&
       deviceOptions.cpuBackendMode!=CpuBackendMode::Scalar)
        throw std::invalid_argument("invalid CPU backend mode");
    if(deviceOptions.sampleCount!=1&&deviceOptions.sampleCount!=2&&
       deviceOptions.sampleCount!=4&&deviceOptions.sampleCount!=8)
        throw std::invalid_argument("render device sample count must be 1, 2, 4, or 8");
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
    resourceManager.clear();shaderSystem.clear();
    for(auto& [name,target]:targets){(void)name;releaseTargetMemory(target);}
    targets.clear();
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
        const std::size_t estimatedBytes=Framebuffer::estimateMemoryUsageBytes(
            width,height,deviceOptions.framebufferMode,deviceOptions.sampleCount);
        std::unique_lock memoryLock(targetMemoryMutex);
        if(estimatedBytes>std::numeric_limits<std::uint64_t>::max()-currentTargetMemoryBytes||
           (deviceOptions.maxTargetMemoryBytes&&
            (currentTargetMemoryBytes>deviceOptions.maxTargetMemoryBytes||
             estimatedBytes>deviceOptions.maxTargetMemoryBytes-currentTargetMemoryBytes)))
            throw std::length_error("render target exceeds the configured memory budget");
        const std::uint64_t peakBytes=currentTargetMemoryBytes+estimatedBytes;
        auto created=std::make_shared<RenderTarget>();
        created->name=std::move(name);
        created->framebuffer=std::make_shared<Framebuffer>(width,height,deviceOptions.framebufferMode,
                                   deviceOptions.sampleCount);
        created->createImageViews();
        created->resizeHandler=[this,weakTarget=std::weak_ptr<RenderTarget>(created)](int newWidth,int newHeight) {
            const auto liveTarget=weakTarget.lock();
            if(!liveTarget)throw std::runtime_error("cannot resize an expired render target");
            resizeTarget(*liveTarget,newWidth,newHeight);
        };
        const auto actualBytes=created->framebuffer->memoryUsageBytes();
        const auto [usageEntry,usageInserted]=targetMemory.emplace(created->framebuffer.get(),actualBytes);
        (void)usageEntry;
        if(!usageInserted)throw std::logic_error("render target framebuffer is already accounted");
        try {
            if(!targets.emplace(created->name,created).second)
                throw std::invalid_argument("render target already exists: "+created->name);
        } catch(...) {
            targetMemory.erase(created->framebuffer.get());
            throw;
        }
        currentTargetMemoryBytes+=actualBytes;
        peakTargetMemoryBytes=std::max(peakTargetMemoryBytes,peakBytes);
        memoryLock.unlock();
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
    const auto found=targets.find(name);
    if(found==targets.end())return false;
    releaseTargetMemory(found->second);
    targets.erase(found);
    diagnostics->info("target","destroyed "+name);
    return true;
}

void RenderDevice::resizeTarget(RenderTarget& target,int width,int height) {
    if(!active())throw std::runtime_error("cannot resize a render target on a shut down device");
    if(!target.framebuffer)throw std::invalid_argument("render target needs a framebuffer");
    if(width>0&&height>0&&deviceOptions.maxTargetPixels&&
       static_cast<std::uint64_t>(width)*static_cast<std::uint64_t>(height)>deviceOptions.maxTargetPixels)
        throw std::length_error("render target exceeds the configured pixel limit");
    const std::size_t estimatedBytes=Framebuffer::estimateMemoryUsageBytes(
        width,height,target.framebuffer->mode(),target.framebuffer->sampleCount);
    std::lock_guard memoryLock(targetMemoryMutex);
    const auto entry=targetMemory.find(target.framebuffer.get());
    if(entry==targetMemory.end()) {
        target.framebuffer->resize(width,height);
        return;
    }
    const std::uint64_t currentWithoutTarget=currentTargetMemoryBytes-entry->second;
    if(estimatedBytes>std::numeric_limits<std::uint64_t>::max()-currentWithoutTarget)
        throw std::length_error("render target memory accounting overflows");
    if(deviceOptions.maxTargetMemoryBytes&&
       (currentWithoutTarget>deviceOptions.maxTargetMemoryBytes||
        estimatedBytes>deviceOptions.maxTargetMemoryBytes-currentWithoutTarget))
        throw std::length_error("render target resize exceeds the configured memory budget");
    const std::uint64_t peakBytes=currentWithoutTarget+estimatedBytes;
    target.framebuffer->resize(width,height);
    const std::size_t actualBytes=target.framebuffer->memoryUsageBytes();
    currentTargetMemoryBytes=currentTargetMemoryBytes-entry->second+actualBytes;
    entry->second=actualBytes;
    peakTargetMemoryBytes=std::max(peakTargetMemoryBytes,peakBytes);
}

void RenderDevice::releaseTargetMemory(const std::shared_ptr<RenderTarget>& target) {
    if(!target)return;
    target->resizeHandler={};
    if(!target->framebuffer)return;
    std::lock_guard memoryLock(targetMemoryMutex);
    const auto entry=targetMemory.find(target->framebuffer.get());
    if(entry==targetMemory.end())return;
    currentTargetMemoryBytes-=entry->second;
    targetMemory.erase(entry);
}

std::uint64_t RenderDevice::targetMemoryUsageBytes() const {
    std::lock_guard memoryLock(targetMemoryMutex);
    return currentTargetMemoryBytes;
}
std::uint64_t RenderDevice::peakTargetMemoryUsageBytes() const {
    std::lock_guard memoryLock(targetMemoryMutex);
    return peakTargetMemoryBytes;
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
    renderer.cpuBackendMode=deviceOptions.cpuBackendMode;
    renderer.sortOpaqueFrontToBack=deviceOptions.sortOpaqueFrontToBack;
    return renderer;
}

} // namespace aethergl
