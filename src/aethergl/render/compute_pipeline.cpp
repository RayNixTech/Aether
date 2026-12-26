#include "compute_pipeline.hpp"
#include "../cpu/cpu_backend.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <functional>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace aethergl {

void ComputePipeline::validate() const {
    if(!kernel)throw std::invalid_argument("compute pipeline needs a kernel");
    if(groupSizeX==0||groupSizeY==0||groupSizeZ==0)
        throw std::invalid_argument("compute workgroup dimensions must be positive");
    if(groupSizeX>1024||groupSizeY>1024||groupSizeZ>1024||
       groupSizeX>1024/groupSizeY||groupSizeX*groupSizeY>1024/groupSizeZ)
        throw std::invalid_argument("compute workgroup cannot exceed 1024 invocations");
}

void ComputePipeline::dispatch(std::uint32_t groupsX,std::uint32_t groupsY,std::uint32_t groupsZ,
                               DescriptorSet& descriptors,unsigned workerCount) const {
    validate();descriptors.validate();
    if(groupsX==0||groupsY==0||groupsZ==0)return;
    const std::uint64_t sizeX=static_cast<std::uint64_t>(groupsX)*groupSizeX;
    const std::uint64_t sizeY=static_cast<std::uint64_t>(groupsY)*groupSizeY;
    const std::uint64_t sizeZ=static_cast<std::uint64_t>(groupsZ)*groupSizeZ;
    if(sizeX>std::numeric_limits<std::uint32_t>::max()||sizeY>std::numeric_limits<std::uint32_t>::max()||
       sizeZ>std::numeric_limits<std::uint32_t>::max()||
       sizeX>std::numeric_limits<std::size_t>::max()/sizeY||
       sizeX*sizeY>std::numeric_limits<std::size_t>::max()/sizeZ)
        throw std::length_error("compute dispatch dimensions exceed addressable invocations");
    const std::size_t total=static_cast<std::size_t>(sizeX*sizeY*sizeZ);
    const unsigned available=std::min(16u,std::max(1u,std::thread::hardware_concurrency()));
    const unsigned workers=threadSafe?std::min<unsigned>(workerCount==0?available:workerCount,
                                                       static_cast<unsigned>(std::min<std::size_t>(total,available))):1u;
    std::atomic<std::size_t> next{0};
    std::atomic<bool> failed{false};
    std::mutex exceptionMutex;
    std::exception_ptr failure;
    std::function<void(unsigned)> run=[&](unsigned) {
        while(!failed.load(std::memory_order_relaxed)) {
            const std::size_t index=next.fetch_add(1,std::memory_order_relaxed);
            if(index>=total)break;
            const auto x=static_cast<std::uint32_t>(index%sizeX);
            const auto y=static_cast<std::uint32_t>((index/sizeX)%sizeY);
            const auto z=static_cast<std::uint32_t>(index/(sizeX*sizeY));
            const ComputeInvocation invocation{
                x/groupSizeX,y/groupSizeY,z/groupSizeZ,
                x%groupSizeX,y%groupSizeY,z%groupSizeZ,x,y,z};
            try { kernel(invocation,descriptors); }
            catch(...) {
                failed.store(true,std::memory_order_relaxed);
                std::lock_guard lock(exceptionMutex);
                if(!failure)failure=std::current_exception();
            }
        }
    };
    const auto invoke=[](unsigned worker,void* context) {
        (*static_cast<const std::function<void(unsigned)>*>(context))(worker);
    };
    if(!aether_cpu_parallel_run(workers,invoke,&run))
        throw std::runtime_error("CPU job system could not start the requested compute workers");
    if(failure)std::rethrow_exception(failure);
}

} // namespace aethergl