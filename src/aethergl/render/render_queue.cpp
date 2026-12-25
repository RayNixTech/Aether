#include "render_queue.hpp"
#include "renderer_detail.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace aethergl {
namespace {
bool materialTransparent(const Material& material,std::unordered_map<const Texture*,bool>& alphaCache) {
    if(material.alphaMode==AlphaMode::Blend)return true;
    if(material.alphaMode==AlphaMode::Mask)return false;
    if(material.color.w<0.999f)return true;
    if(!material.texture)return false;
    const auto [it,inserted]=alphaCache.try_emplace(material.texture.get(),false);
    if(inserted)it->second=std::any_of(material.texture->pixels.begin(),material.texture->pixels.end(),
                                      [](Color color){return color.a<255;});
    return it->second;
}
bool commandTransparent(const Mesh& mesh,const Material* material,
                        std::unordered_map<const Texture*,bool>& alphaCache) {
    if(material&&material->alphaMode==AlphaMode::Mask)return false;
    if(material&&materialTransparent(*material,alphaCache))return true;
    if(!material&&std::any_of(mesh.materials.begin(),mesh.materials.end(),
       [&](const auto& entry){return materialTransparent(entry.second,alphaCache);}))return true;
    return std::any_of(mesh.colors.begin(),mesh.colors.end(),[](Vec4 color){return color.w<0.999f;});
}
struct PipelineRestore {
    Renderer& renderer;
    PipelineState state;
    ~PipelineRestore(){renderer.pipeline=state;}
};

struct BoundingSphere { Vec3 center{}; float radius=0; };

class RenderWorkerPool {
public:
    static RenderWorkerPool& instance() {
        static RenderWorkerPool pool;
        return pool;
    }
    void run(unsigned count,const std::function<void(unsigned)>& job) {
        count=std::min(16u,std::max(1u,count));
        std::lock_guard dispatchLock(dispatchMutex_);
        ensureWorkers(count);
        std::unique_lock lock(mutex_);
        taskCount_=count;
        completed_=0;
        task_=&job;
        ++generation_;
        start_.notify_all();
        done_.wait(lock,[this]{return completed_==taskCount_;});
        task_=nullptr;
    }
private:
    std::mutex dispatchMutex_,mutex_;
    std::condition_variable start_,done_;
    std::vector<std::thread> workers_;
    const std::function<void(unsigned)>* task_=nullptr;
    std::uint64_t generation_=0;
    unsigned taskCount_=0,completed_=0;
    bool stopping_=false;

    RenderWorkerPool()=default;
    ~RenderWorkerPool() {
        {std::lock_guard lock(mutex_);stopping_=true;}
        start_.notify_all();
        for(auto& thread:workers_)if(thread.joinable())thread.join();
    }
    void worker(unsigned id) {
        std::uint64_t seenGeneration=0;
        for(;;) {
            std::unique_lock lock(mutex_);
            start_.wait(lock,[this,seenGeneration]{return stopping_||generation_!=seenGeneration;});
            if(stopping_)return;
            seenGeneration=generation_;
            if(id>=taskCount_)continue;
            const auto* task=task_;
            lock.unlock();
            (*task)(id);
            lock.lock();
            ++completed_;
            if(completed_==taskCount_)done_.notify_one();
        }
    }
    void ensureWorkers(unsigned count) {
        count=std::min(16u,std::max(1u,count));
        workers_.reserve(count);
        while(workers_.size()<count) {
            const unsigned id=static_cast<unsigned>(workers_.size());
            workers_.emplace_back([this,id]{worker(id);});
        }
    }
};

BoundingSphere boundsOf(const Mesh& mesh) {
    if(mesh.positions.empty())return{};
    Vec3 minimum=mesh.positions.front(),maximum=mesh.positions.front();
    for(const Vec3 position:mesh.positions) {
        minimum.x=std::min(minimum.x,position.x);minimum.y=std::min(minimum.y,position.y);minimum.z=std::min(minimum.z,position.z);
        maximum.x=std::max(maximum.x,position.x);maximum.y=std::max(maximum.y,position.y);maximum.z=std::max(maximum.z,position.z);
    }
    const Vec3 center=(minimum+maximum)*0.5f;
    float radiusSquared=0;
    for(const Vec3 position:mesh.positions)radiusSquared=std::max(radiusSquared,aether::dot(position-center,position-center));
    return{center,std::sqrt(radiusSquared)};
}

bool outsideFrustum(const Mat4& clipFromLocal,const BoundingSphere& sphere) {
    if(sphere.radius<=0)return false;
    const Vec4 center=clipFromLocal*Vec4(sphere.center,1);
    constexpr std::array<std::array<float,4>,6> planes{{
        {{1,0,0,1}},{{-1,0,0,1}},{{0,1,0,1}},{{0,-1,0,1}},{{0,0,1,1}},{{0,0,-1,1}}
    }};
    for(const auto& plane:planes) {
        const float distance=plane[0]*center.x+plane[1]*center.y+plane[2]*center.z+plane[3]*center.w;
        const float x=plane[0]*clipFromLocal.at(0,0)+plane[1]*clipFromLocal.at(1,0)+plane[2]*clipFromLocal.at(2,0)+plane[3]*clipFromLocal.at(3,0);
        const float y=plane[0]*clipFromLocal.at(0,1)+plane[1]*clipFromLocal.at(1,1)+plane[2]*clipFromLocal.at(2,1)+plane[3]*clipFromLocal.at(3,1);
        const float z=plane[0]*clipFromLocal.at(0,2)+plane[1]*clipFromLocal.at(1,2)+plane[2]*clipFromLocal.at(2,2)+plane[3]*clipFromLocal.at(3,2);
        const float radius=sphere.radius*std::sqrt(x*x+y*y+z*z);
        if(distance < -radius)return true;
    }
    return false;
}
}

void RenderQueue::submit(std::shared_ptr<const Mesh> mesh,Mat4 model,
                         std::shared_ptr<const Material> material,bool wireframe,
                         Color wireColor,std::shared_ptr<const ShaderProgram> shader) {
    if(!mesh)throw std::invalid_argument("render queue cannot submit a null mesh");
    if(shader)shader->validate();
    const bool transparent=commandTransparent(*mesh,material.get(),textureAlphaCache);
    commands.push_back({std::move(mesh),model,std::move(material),std::move(shader),
                        wireframe,wireColor,transparent});
}

void RenderQueue::submitInstances(std::shared_ptr<const Mesh> mesh,std::vector<Mat4> transforms,
                                  std::shared_ptr<const Material> material,bool wireframe,
                                  Color wireColor,std::shared_ptr<const ShaderProgram> shader) {
    if(!mesh)throw std::invalid_argument("render queue cannot submit a null instanced mesh");
    if(transforms.empty())return;
    if(shader)shader->validate();
    const bool transparent=commandTransparent(*mesh,material.get(),textureAlphaCache);
    DrawCommand command;command.mesh=std::move(mesh);command.material=std::move(material);
    command.shader=std::move(shader);command.wireframe=wireframe;command.wireColor=wireColor;
    command.transparent=transparent;command.instanceTransforms=std::move(transforms);
    commands.push_back(std::move(command));
}

void RenderQueue::execute(Renderer& renderer,const Camera& camera,
                          const std::vector<PointLight>& lights,const Fog* fog,
                          const std::vector<SpotLight>& spotLights,
                          const std::vector<DirectionalLight>& directionalLights) const {
    renderer.ensureActive();
    if(renderer.diagnostics)++renderer.diagnostics->statistics.queueFlushes;
    std::size_t instanceCount=commands.size(),expandedCount=0;
    for(const DrawCommand& command:commands)if(!command.instanceTransforms.empty()) {
        instanceCount+=command.instanceTransforms.size()-1;expandedCount+=command.instanceTransforms.size();
    }
    expandedInstances.clear();expandedInstances.reserve(expandedCount);
    std::vector<const DrawCommand*> frameCommands;frameCommands.reserve(instanceCount);
    for(const DrawCommand& command:commands) {
        if(command.instanceTransforms.empty()){frameCommands.push_back(&command);continue;}
        for(const Mat4& transform:command.instanceTransforms) {
            DrawCommand expanded;expanded.mesh=command.mesh;expanded.model=transform;
            expanded.material=command.material;expanded.shader=command.shader;
            expanded.wireframe=command.wireframe;expanded.wireColor=command.wireColor;
            expanded.transparent=command.transparent;
            expandedInstances.push_back(std::move(expanded));
            frameCommands.push_back(&expandedInstances.back());
        }
    }
    std::vector<const DrawCommand*> opaque,transparent;
    opaque.reserve(frameCommands.size());transparent.reserve(frameCommands.size());
    const Mat4 view=camera.view();
    const Mat4 projection=camera.projection();
    const Mat4 viewProjection=projection*view;
    std::unordered_map<const Mesh*,BoundingSphere> bounds;
    bounds.reserve(frameCommands.size());
    std::unordered_set<const Mesh*> validatedMeshes;
    std::unordered_set<const Material*> validatedMaterials;
    std::unordered_set<const ShaderProgram*> validatedShaders;
    validatedMeshes.reserve(frameCommands.size());validatedMaterials.reserve(frameCommands.size());validatedShaders.reserve(frameCommands.size());
    for(const DrawCommand* commandPtr:frameCommands) {
        const DrawCommand& command=*commandPtr;
        if(validatedMeshes.insert(command.mesh.get()).second)command.mesh->validate();
        if(command.material&&validatedMaterials.insert(command.material.get()).second)command.material->validate();
        if(command.shader&&validatedShaders.insert(command.shader.get()).second)command.shader->validate();
    }
    for(const PointLight& light:lights)light.validate();
    for(const SpotLight& light:spotLights)light.validate();
    for(const DirectionalLight& light:directionalLights)light.validate();
    if(fog)fog->validate();
    for(const DrawCommand* commandPtr:frameCommands) {
        const DrawCommand& command=*commandPtr;
        auto [it,inserted]=bounds.try_emplace(command.mesh.get());
        if(inserted)it->second=boundsOf(*command.mesh);
        if(outsideFrustum(viewProjection*command.model,it->second)) {
            if(renderer.diagnostics)++renderer.diagnostics->statistics.culledObjects;
            continue;
        }
        (command.transparent?transparent:opaque).push_back(&command);
    }
    std::unordered_map<const DrawCommand*,std::vector<detail::PreparedVertex>> preparedVertices;
    preparedVertices.reserve(opaque.size()+transparent.size());
    auto prepare=[&](const DrawCommand* command) {
        if(!command->mesh->materialIds.empty()&&command->mesh->materialIds.size()==command->mesh->triangles.size()&&
           !command->material&&!command->mesh->materials.empty())return;
        const bool needsNormal=!lights.empty()||!spotLights.empty()||!directionalLights.empty()||
            (command->shader&&(command->shader->vertex||command->shader->fragment));
        preparedVertices.emplace(command,renderer.prepareMeshVertices(*command->mesh,command->model,view,projection,
            command->material.get(),needsNormal,fog,camera.position,command->shader.get()));
    };
    for(const DrawCommand* command:opaque)prepare(command);
    for(const DrawCommand* command:transparent)prepare(command);
    const auto& sharedPreparedVertices=preparedVertices;
    if(renderer.sortOpaqueFrontToBack)std::stable_sort(opaque.begin(),opaque.end(),[&](const DrawCommand* a,const DrawCommand* b) {
        const Vec3 centerA=aether::transformPoint(a->model,bounds.at(a->mesh.get()).center)-camera.position;
        const Vec3 centerB=aether::transformPoint(b->model,bounds.at(b->mesh.get()).center)-camera.position;
        return aether::dot(centerA,centerA)<aether::dot(centerB,centerB);
    });
    std::stable_sort(transparent.begin(),transparent.end(),[&](const DrawCommand* a,const DrawCommand* b) {
        const Vec3 da=aether::transformPoint(a->model,bounds.at(a->mesh.get()).center)-camera.position;
        const Vec3 db=aether::transformPoint(b->model,bounds.at(b->mesh.get()).center)-camera.position;
        return aether::dot(da,da)>aether::dot(db,db);
    });
    const PipelineState baseState=renderer.pipeline;
    if(baseState.scissorTest&&(baseState.scissor.width<=0||baseState.scissor.height<=0))
        throw std::invalid_argument("scissor dimensions must be positive when enabled");
    auto draw=[&](Renderer& target,const DrawCommand& command) {
        const auto prepared=sharedPreparedVertices.find(&command);
        target.drawMeshPrepared(*command.mesh,command.model,view,projection,
                                command.material.get(),lights,0.2f,fog,camera.position,
                                command.wireframe,command.wireColor,spotLights,directionalLights,
                                command.shader.get(),true,
                                prepared==sharedPreparedVertices.end()?nullptr:&prepared->second);
    };

    const unsigned maxWorkers=std::min(16u,std::max(1u,std::thread::hardware_concurrency()));
    unsigned requested=renderer.workerCount==0?maxWorkers:std::min(renderer.workerCount,maxWorkers);
    requested=std::min(requested,static_cast<unsigned>(std::max(1,renderer.framebuffer.height)));
    std::uint64_t visibleTriangles=0;
    for(const DrawCommand* command:opaque)visibleTriangles+=command->mesh->triangles.size();
    for(const DrawCommand* command:transparent)visibleTriangles+=command->mesh->triangles.size();
    const bool callbacksSafe=std::all_of(opaque.begin(),opaque.end(),[](const DrawCommand* command) {
        return !command->shader||command->shader->threadSafe;
    })&&std::all_of(transparent.begin(),transparent.end(),[](const DrawCommand* command) {
        return !command->shader||command->shader->threadSafe;
    });
    const std::uint64_t area=static_cast<std::uint64_t>(std::max(0,renderer.framebuffer.width))*
                             static_cast<std::uint64_t>(std::max(0,renderer.framebuffer.height));
    const std::uint64_t parallelTriangleThreshold=area?std::max<std::uint64_t>(1,(4000000ULL+area-1)/area):1;
    const bool parallel=requested>1&&visibleTriangles>=parallelTriangleThreshold&&area>=160000&&
                        callbacksSafe&&preparedVertices.size()==opaque.size()+transparent.size();
    if(!parallel) {
        if(requested>1&&!callbacksSafe&&renderer.diagnostics)
            renderer.diagnostics->warning("render queue","parallel rendering skipped because a shader callback is not marked thread-safe");
        PipelineRestore restore{renderer,baseState};
        for(const DrawCommand* command:opaque)draw(renderer,*command);
        for(const DrawCommand* command:transparent) {
            renderer.pipeline=baseState;
            renderer.pipeline.depthWrite=false;
            if(renderer.pipeline.blend==BlendMode::Opaque)renderer.pipeline.blend=BlendMode::Alpha;
            draw(renderer,*command);
        }
        return;
    }

    const long long scissorRight=baseState.scissorTest?
        static_cast<long long>(baseState.scissor.x)+baseState.scissor.width:renderer.framebuffer.width;
    const long long scissorBottom=baseState.scissorTest?
        static_cast<long long>(baseState.scissor.y)+baseState.scissor.height:renderer.framebuffer.height;
    const int areaLeft=static_cast<int>(std::clamp<long long>(baseState.scissorTest?baseState.scissor.x:0,
                                                               0,renderer.framebuffer.width));
    const int areaTop=static_cast<int>(std::clamp<long long>(baseState.scissorTest?baseState.scissor.y:0,
                                                              0,renderer.framebuffer.height));
    const int areaRight=static_cast<int>(std::clamp<long long>(scissorRight,0,renderer.framebuffer.width));
    const int areaBottom=static_cast<int>(std::clamp<long long>(scissorBottom,0,renderer.framebuffer.height));
    const int areaWidth=areaRight-areaLeft,areaHeight=areaBottom-areaTop;
    if(areaWidth<=0||areaHeight<=0)return;

    // A couple more tiles than workers gives the persistent pool room to balance
    // scenes where some parts of the framebuffer contain much more geometry.
    constexpr unsigned tilesPerWorker=2;
    const unsigned desiredTiles=requested*tilesPerWorker;
    const double aspect=static_cast<double>(areaWidth)/std::max(1,areaHeight);
    unsigned columns=static_cast<unsigned>(std::ceil(std::sqrt(desiredTiles*aspect)));
    columns=std::clamp(columns,1u,static_cast<unsigned>(std::max(1,areaWidth)));
    unsigned rows=(desiredTiles+columns-1)/columns;
    rows=std::clamp(rows,1u,static_cast<unsigned>(std::max(1,areaHeight)));
    const std::size_t tileCount=static_cast<std::size_t>(columns)*rows;

    std::mutex errorMutex;
    std::exception_ptr failure;
    std::atomic<std::size_t> nextTile{0};
    std::vector<std::shared_ptr<RenderDebug>> workerDiagnostics(requested);
    auto renderTiles=[&](unsigned worker) {
        try {
            auto localDebug=std::make_shared<RenderDebug>();
            workerDiagnostics[worker]=localDebug;
            Renderer target(renderer.framebuffer,localDebug,renderer.deviceToken);
            target.pipeline=baseState;
            target.workerCount=1;
            while(true) {
                const std::size_t tile=nextTile.fetch_add(1,std::memory_order_relaxed);
                if(tile>=tileCount)break;
                const unsigned column=static_cast<unsigned>(tile%columns);
                const unsigned row=static_cast<unsigned>(tile/columns);
                const int x0=areaLeft+static_cast<int>(static_cast<long long>(areaWidth)*column/columns);
                const int x1=areaLeft+static_cast<int>(static_cast<long long>(areaWidth)*(column+1)/columns);
                const int y0=areaTop+static_cast<int>(static_cast<long long>(areaHeight)*row/rows);
                const int y1=areaTop+static_cast<int>(static_cast<long long>(areaHeight)*(row+1)/rows);
                target.pipeline=baseState;
                target.pipeline.scissorTest=true;
                target.pipeline.scissor={x0,y0,x1-x0,y1-y0};
                const PipelineState tileState=target.pipeline;
                for(const DrawCommand* command:opaque)draw(target,*command);
                for(const DrawCommand* command:transparent) {
                    target.pipeline=tileState;
                    target.pipeline.depthWrite=false;
                    if(target.pipeline.blend==BlendMode::Opaque)target.pipeline.blend=BlendMode::Alpha;
                    draw(target,*command);
                }
            }
        } catch(...) {
            std::lock_guard lock(errorMutex);
            if(!failure)failure=std::current_exception();
        }
    };
    RenderWorkerPool::instance().run(requested,renderTiles);
    if(renderer.diagnostics) {
        std::uint64_t tileDrawCalls=0,tileSubmittedTriangles=0,tileCulledTriangles=0;
        auto& destination=renderer.diagnostics->statistics;
        for(const auto& workerDebug:workerDiagnostics)if(workerDebug) {
            const auto& source=workerDebug->statistics;
            tileDrawCalls+=source.drawCalls;
            tileSubmittedTriangles+=source.submittedTriangles;
            tileCulledTriangles+=source.culledTriangles;
            destination.rasterizedFragments+=source.rasterizedFragments;
            destination.depthRejectedFragments+=source.depthRejectedFragments;
            for(const auto& message:workerDebug->messages)
                renderer.diagnostics->log(message.severity,message.subsystem,message.message);
        }
        // These counters describe submitted work, so undo the repeated command
        // setup performed once per tile. Fragment counters remain additive.
        destination.drawCalls+=tileDrawCalls/tileCount;
        destination.submittedTriangles+=tileSubmittedTriangles/tileCount;
        destination.culledTriangles+=tileCulledTriangles/tileCount;
    }
    if(failure)std::rethrow_exception(failure);
}

} // namespace aethergl
