#pragma once

#include "resource_bindings.hpp"

#include <cstdint>
#include <functional>

namespace aethergl {

struct ComputeInvocation {
    std::uint32_t groupX=0,groupY=0,groupZ=0;
    std::uint32_t localX=0,localY=0,localZ=0;
    std::uint32_t globalX=0,globalY=0,globalZ=0;
};

class ComputePipeline {
public:
    using Kernel=std::function<void(const ComputeInvocation&,DescriptorSet&)>;
    std::uint32_t groupSizeX=1,groupSizeY=1,groupSizeZ=1;
    bool threadSafe=false;
    Kernel kernel;

    void validate() const;
    void dispatch(std::uint32_t groupsX,std::uint32_t groupsY,std::uint32_t groupsZ,
                  DescriptorSet& descriptors,unsigned workerCount=0) const;
};

} // namespace aethergl