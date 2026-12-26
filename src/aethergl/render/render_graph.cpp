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
Renderer RenderGraphContext::rendererFor(const std::string& name)const {
    return device.createRenderer(resource(name));
}

void RenderGraph::importTarget(std::string name,std::shared_ptr<RenderTarget> target) {
    if(name.empty()||!target||!target->framebuffer)throw std::invalid_argument("invalid imported render graph target");
    if(!resources.emplace(std::move(name),std::move(target)).second)
        throw std::invalid_argument("render graph resource already exists");
}

void RenderGraph::createTransient(std::string name,int width,int height,FramebufferMode mode,unsigned sampleCount) {
    if(name.empty())throw std::invalid_argument("render graph resource name cannot be empty");
    if(resources.find(name)!=resources.end())throw std::invalid_argument("render graph resource already exists: "+name);
    auto target=std::make_shared<RenderTarget>();
    target->name=name;target->framebuffer=std::make_shared<Framebuffer>(width,height,mode,sampleCount);
    target->createImageViews();
    resources.emplace(name,std::move(target));
    transientResources.insert(std::move(name));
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

void RenderGraph::clear(){orderedPasses.clear();resources.clear();transientResources.clear();}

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
    std::vector<std::unordered_set<std::string>> writesByPass(orderedPasses.size());
    std::vector<std::unordered_set<std::string>> readsByPass(orderedPasses.size());
    std::unordered_map<std::string,std::vector<std::size_t>> writers;
    writers.reserve(resources.size());
    for(std::size_t i=0;i<orderedPasses.size();++i) {
        const auto& pass=orderedPasses[i];
        if(resources.find(pass.output)==resources.end())throw std::invalid_argument("unknown output resource in pass "+pass.name+": "+pass.output);
        auto& uniqueWrites=writesByPass[i];
        uniqueWrites.insert(pass.output);
        for(const auto& write:pass.writes) {
            if(resources.find(write)==resources.end())throw std::invalid_argument("unknown written resource in pass "+pass.name+": "+write);
            if(write!=pass.output&&!uniqueWrites.insert(write).second)
                throw std::invalid_argument("duplicate written resource in pass "+pass.name+": "+write);
            if(write!=pass.output)uniqueWrites.insert(write);
        }
        for(const auto& write:uniqueWrites)writers[write].push_back(i);
        auto& uniqueReads=readsByPass[i];
        for(const auto& read:pass.reads) {
            if(uniqueWrites.contains(read))throw std::invalid_argument("render graph pass cannot read and write the same resource: "+pass.name);
            if(resources.find(read)==resources.end())throw std::invalid_argument("unknown input resource in pass "+pass.name+": "+read);
            uniqueReads.insert(read);
        }
    }
    for(std::size_t i=0;i<orderedPasses.size();++i) {
        const auto& pass=orderedPasses[i];
        for(const auto& read:readsByPass[i]) {
            const auto found=writers.find(read);
            if(found==writers.end()) {
                if(transientResources.contains(read))throw std::invalid_argument("transient resource is read but never written: "+read);
                continue;
            }
            const auto& resourceWriters=found->second;
            const auto next=std::lower_bound(resourceWriters.begin(),resourceWriters.end(),i);
            if(next!=resourceWriters.begin()) {
                addDependency(*std::prev(next),i);
                if(next!=resourceWriters.end())addDependency(i,*next);
            } else if(transientResources.contains(read)) {
                addDependency(*next,i);
                const auto later=std::next(next);
                if(later!=resourceWriters.end())addDependency(i,*later);
            } else if(next!=resourceWriters.end())addDependency(i,*next);
        }
        for(const auto& write:writesByPass[i]) {
            const auto& resourceWriters=writers.at(write);
            const auto current=std::lower_bound(resourceWriters.begin(),resourceWriters.end(),i);
            if(current!=resourceWriters.begin())addDependency(*std::prev(current),i);
        }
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
    struct ResourceLife { std::string name;std::size_t first=0,last=0; };
    std::unordered_map<std::string,std::pair<std::size_t,std::size_t>> lifetimes;
    const auto markUse=[&](const std::string& resource,std::size_t passIndex) {
        auto [life,inserted]=lifetimes.try_emplace(resource,passIndex,passIndex);
        if(!inserted) {life->second.first=std::min(life->second.first,passIndex);life->second.second=passIndex;}
    };
    for(std::size_t passIndex=0;passIndex<order.size();++passIndex) {
        const auto& pass=*byName.at(order[passIndex]);
        markUse(pass.output,passIndex);
        for(const auto& read:pass.reads)markUse(read,passIndex);
        for(const auto& write:pass.writes)markUse(write,passIndex);
    }
    std::vector<ResourceLife> transientLives;
    for(const auto& name:transientResources)if(const auto found=lifetimes.find(name);found!=lifetimes.end())
        transientLives.push_back({name,found->second.first,found->second.second});
    std::sort(transientLives.begin(),transientLives.end(),[](const auto& left,const auto& right) {
        return left.first==right.first?left.name<right.name:left.first<right.first;
    });
    struct AliasSlot {
        std::shared_ptr<Framebuffer> framebuffer;
        std::size_t last=0;
    };
    std::vector<AliasSlot> aliases;
    for(const ResourceLife& life:transientLives) {
        auto target=resources.at(life.name);
        const auto& framebuffer=target->framebuffer;
        auto slot=std::find_if(aliases.begin(),aliases.end(),[&](const AliasSlot& alias) {
            return alias.last<life.first&&alias.framebuffer->width==framebuffer->width&&
                   alias.framebuffer->height==framebuffer->height&&alias.framebuffer->mode()==framebuffer->mode()&&
                   alias.framebuffer->sampleCount==framebuffer->sampleCount;
        });
        if(slot==aliases.end())aliases.push_back({framebuffer,life.last});
        else {
            target->framebuffer=slot->framebuffer;
            target->createImageViews();
            slot->last=life.last;
        }
    }
    for(const auto& name:order) {
        const auto& pass=*byName.at(name);
        auto output=resources.at(pass.output);
        auto renderer=device.createRenderer(output);
        renderer.pipeline=pass.state;
        renderer.beginPass(pass.renderPass);
        RenderGraphContext context(renderer,device,resources);
        pass.execute(context);
        renderer.endPass(pass.renderPass);
        output->framebuffer->resolveSamples();
        for(const auto& written:pass.writes)resources.at(written)->framebuffer->resolveSamples();
    }
}

} // namespace aethergl
