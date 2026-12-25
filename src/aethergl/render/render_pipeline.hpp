#pragma once

#include "renderer.hpp"

#include <functional>
#include <string>
#include <vector>

namespace aethergl {

struct PipelinePass {
    std::string name;
    RenderPass renderPass{};
    PipelineState state{};
    std::function<void(Renderer&)> execute;
};

class RenderPipeline {
public:
    void add(PipelinePass pass);
    bool erase(const std::string& name);
    void clear();
    void execute(Renderer& renderer) const;
    const std::vector<PipelinePass>& passes() const{return orderedPasses;}
    std::size_t size() const{return orderedPasses.size();}
private:
    std::vector<PipelinePass> orderedPasses;
};

} // namespace aethergl
