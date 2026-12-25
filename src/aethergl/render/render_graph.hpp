#pragma once

#include "render_device.hpp"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace aethergl {

struct RenderGraphPass {
    std::string name;
    std::string output;
    std::vector<std::string> reads;
    std::vector<std::string> after;
    RenderPass renderPass{};
    PipelineState state{};
    std::function<void(class RenderGraphContext&)> execute;
};

class RenderGraphContext {
public:
    Renderer& renderer;
    std::shared_ptr<RenderTarget> resource(const std::string& name)const;
private:
    friend class RenderGraph;
    const std::unordered_map<std::string,std::shared_ptr<RenderTarget>>& resources;
    RenderGraphContext(Renderer& renderer_,const std::unordered_map<std::string,std::shared_ptr<RenderTarget>>& resources_)
        :renderer(renderer_),resources(resources_){}
};

class RenderGraph {
public:
    void importTarget(std::string name,std::shared_ptr<RenderTarget> target);
    void createTransient(std::string name,int width,int height,
                         FramebufferMode mode=FramebufferMode::HDR);
    void addPass(RenderGraphPass pass);
    bool removePass(const std::string& name);
    void clear();
    std::vector<std::string> compile()const;
    void execute(RenderDevice& device)const;
    const std::vector<RenderGraphPass>& passes()const noexcept{return orderedPasses;}
private:
    std::unordered_map<std::string,std::shared_ptr<RenderTarget>> resources;
    std::vector<RenderGraphPass> orderedPasses;
};

} // namespace aethergl
