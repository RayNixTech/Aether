#include "render_graph.hpp"

#include <algorithm>
#include <functional>
#include <queue>
#include <stdexcept>
#include <unordered_set>

namespace aethergl {

std::shared_ptr<RenderTarget> RenderGraphContext::resource(const std::string& name)const {
    const auto found=resources.find(name);
    if(found==resources.end())throw std::out_of_range("render graph resource not found: "+name);
    return found->second;
}

void RenderGraph::importTarget(std::string name,std::shared_ptr<RenderTarget> target) {
    if(name.empty()||!target||!target->framebuffer)throw std::invalid_argument("invalid imported render graph target");
    if(!resources.emplace(std::move(name),std::move(target)).second)
        throw std::invalid_argument("render graph resource already exists");
}

void RenderGraph::createTransient(std::string name,int width,int height,FramebufferMode mode) {
    if(name.empty())throw std::invalid_argument("render graph resource name cannot be empty");
    if(resources.find(name)!=resources.end())throw std::invalid_argument("render graph resource already exists: "+name);
    auto target=std::make_shared<RenderTarget>();
    target->name=name;target->framebuffer=std::make_shared<Framebuffer>(width,height,mode);
    resources.emplace(std::move(name),std::move(target));
}

void RenderGraph::addPass(RenderGraphPass pass) {
    if(pass.name.empty()||pass.output.empty()||!pass.execute)
        throw std::invalid_argument("render graph pass needs a name, output resource, and callback");
    if(std::any_of(orderedPasses.begin(),orderedPasses.end(),[&](const auto& current){return current.name==pass.name;}))
        throw std::invalid_argument("render graph pass name already exists: "+pass.name);
    orderedPasses.push_back(std::move(pass));
}

bool RenderGraph::removePass(const std::string& name) {
    const auto found=std::find_if(orderedPasses.begin(),orderedPasses.end(),[&](const auto& pass){return pass.name==name;});
    if(found==orderedPasses.end())return false;
    orderedPasses.erase(found);return true;
}

void RenderGraph::clear(){orderedPasses.clear();resources.clear();}

std::vector<std::string> RenderGraph::compile()const {
    std::unordered_map<std::string,std::size_t> passIndex;
    passIndex.reserve(orderedPasses.size());
    for(std::size_t i=0;i<orderedPasses.size();++i)passIndex.emplace(orderedPasses[i].name,i);
    std::vector<std::vector<std::size_t>> edges(orderedPasses.size());
    std::vector<std::size_t> indegree(orderedPasses.size());
    auto addDependency=[&](std::size_t before,std::size_t after) {
        auto& outgoing=edges[before];
        if(std::find(outgoing.begin(),outgoing.end(),after)==outgoing.end()) {outgoing.push_back(after);++indegree[after];}
    };
    std::unordered_map<std::string,std::size_t> lastWriter;
    lastWriter.reserve(resources.size());
    for(std::size_t i=0;i<orderedPasses.size();++i) {
        const auto& pass=orderedPasses[i];
        if(resources.find(pass.output)==resources.end())throw std::invalid_argument("unknown output resource in pass "+pass.name+": "+pass.output);
        std::unordered_set<std::string> uniqueReads;
        for(const auto& read:pass.reads) {
            if(read==pass.output)throw std::invalid_argument("render graph pass cannot read and write the same resource: "+pass.name);
            if(resources.find(read)==resources.end())throw std::invalid_argument("unknown input resource in pass "+pass.name+": "+read);
            if(!uniqueReads.insert(read).second)continue;
            if(const auto writer=lastWriter.find(read);writer!=lastWriter.end())addDependency(writer->second,i);
        }
        if(const auto writer=lastWriter.find(pass.output);writer!=lastWriter.end())addDependency(writer->second,i);
        lastWriter.insert_or_assign(pass.output,i);
        for(const auto& dependency:pass.after) {
            const auto found=passIndex.find(dependency);
            if(found==passIndex.end())throw std::invalid_argument("unknown pass dependency: "+dependency);
            if(found->second==i)throw std::invalid_argument("render graph pass cannot depend on itself");
            addDependency(found->second,i);
        }
    }
    std::priority_queue<std::size_t,std::vector<std::size_t>,std::greater<>> ready;
    for(std::size_t i=0;i<indegree.size();++i)if(indegree[i]==0)ready.push(i);
    std::vector<std::string> order;order.reserve(orderedPasses.size());
    while(!ready.empty()) {
        const std::size_t current=ready.top();ready.pop();order.push_back(orderedPasses[current].name);
        for(const auto next:edges[current])if(--indegree[next]==0)ready.push(next);
    }
    if(order.size()!=orderedPasses.size())throw std::invalid_argument("render graph contains a dependency cycle");
    return order;
}

void RenderGraph::execute(RenderDevice& device)const {
    if(!device.active())throw std::runtime_error("cannot execute a render graph on a shut down device");
    const auto order=compile();
    std::unordered_map<std::string,const RenderGraphPass*> byName;
    byName.reserve(orderedPasses.size());
    for(const auto& pass:orderedPasses)byName.emplace(pass.name,&pass);
    for(const auto& name:order) {
        const auto& pass=*byName.at(name);
        auto output=resources.at(pass.output);
        auto renderer=device.createRenderer(output);
        renderer.pipeline=pass.state;
        renderer.beginPass(pass.renderPass);
        RenderGraphContext context(renderer,resources);
        pass.execute(context);
    }
}

} // namespace aethergl
