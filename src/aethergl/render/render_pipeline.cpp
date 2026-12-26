#include "render_pipeline.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace aethergl {
namespace {
struct RestoreState {
    Renderer& renderer;
    PipelineState state;
    ~RestoreState(){renderer.pipeline=state;}
};
}

void RenderPipeline::add(PipelinePass pass) {
    if(pass.name.empty())throw std::invalid_argument("pipeline pass name cannot be empty");
    if(!pass.execute)throw std::invalid_argument("pipeline pass needs an execute callback");
    if(std::any_of(orderedPasses.begin(),orderedPasses.end(),[&](const auto& current){return current.name==pass.name;}))
        throw std::invalid_argument("pipeline pass already exists: "+pass.name);
    orderedPasses.push_back(std::move(pass));
}
bool RenderPipeline::erase(const std::string& name) {
    const auto it=std::find_if(orderedPasses.begin(),orderedPasses.end(),[&](const auto& pass){return pass.name==name;});
    if(it==orderedPasses.end())return false;
    orderedPasses.erase(it);return true;
}
void RenderPipeline::clear(){orderedPasses.clear();}
void RenderPipeline::execute(Renderer& renderer) const {
    renderer.ensureActive();
    RestoreState restore{renderer,renderer.pipeline};
    for(const PipelinePass& pass:orderedPasses) {
        renderer.pipeline=pass.state;
        if(renderer.diagnostics)renderer.diagnostics->info("pipeline","begin pass: "+pass.name);
        try {
            renderer.beginPass(pass.renderPass);
            pass.execute(renderer);
            renderer.endPass(pass.renderPass);
        } catch(const std::exception& error) {
            if(renderer.diagnostics)renderer.diagnostics->error("pipeline",pass.name+": "+error.what());
            throw;
        }
    }
}

} // namespace aethergl
