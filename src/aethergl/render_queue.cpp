#include "render_queue.hpp"

#include <algorithm>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace aethergl {
namespace {
bool materialTransparent(const Material& material) {
    if(material.alphaMode==AlphaMode::Blend)return true;
    if(material.alphaMode==AlphaMode::Mask)return false;
    if(material.color.w<0.999f)return true;
    return material.texture&&std::any_of(material.texture->pixels.begin(),material.texture->pixels.end(),
                                         [](Color color){return color.a<255;});
}
bool commandTransparent(const Mesh& mesh,const Material* material) {
    if(material&&material->alphaMode==AlphaMode::Mask)return false;
    if(material&&materialTransparent(*material))return true;
    if(!material&&std::any_of(mesh.materials.begin(),mesh.materials.end(),
       [](const auto& entry){return materialTransparent(entry.second);}))return true;
    return std::any_of(mesh.colors.begin(),mesh.colors.end(),[](Vec4 color){return color.w<0.999f;});
}
struct PipelineRestore {
    Renderer& renderer;
    PipelineState state;
    ~PipelineRestore(){renderer.pipeline=state;}
};
}

void RenderQueue::submit(std::shared_ptr<const Mesh> mesh,Mat4 model,
                         std::shared_ptr<const Material> material,bool wireframe,
                         Color wireColor,std::shared_ptr<const ShaderProgram> shader) {
    if(!mesh)throw std::invalid_argument("render queue cannot submit a null mesh");
    if(shader)shader->validate();
    const bool transparent=commandTransparent(*mesh,material.get());
    commands.push_back({std::move(mesh),model,std::move(material),std::move(shader),
                        wireframe,wireColor,transparent});
}

void RenderQueue::execute(Renderer& renderer,const Camera& camera,
                          const std::vector<PointLight>& lights,const Fog* fog,
                          const std::vector<SpotLight>& spotLights,
                          const std::vector<DirectionalLight>& directionalLights) const {
    renderer.ensureActive();
    if(renderer.diagnostics)++renderer.diagnostics->statistics.queueFlushes;
    std::vector<const DrawCommand*> opaque,transparent;
    opaque.reserve(commands.size());transparent.reserve(commands.size());
    for(const DrawCommand& command:commands)(command.transparent?transparent:opaque).push_back(&command);
    std::stable_sort(transparent.begin(),transparent.end(),[&](const DrawCommand* a,const DrawCommand* b) {
        const Vec3 da=aether::transformPoint(a->model,{})-camera.position;
        const Vec3 db=aether::transformPoint(b->model,{})-camera.position;
        return aether::dot(da,da)>aether::dot(db,db);
    });
    const PipelineState baseState=renderer.pipeline;
    if(baseState.scissorTest&&(baseState.scissor.width<=0||baseState.scissor.height<=0))
        throw std::invalid_argument("scissor dimensions must be positive when enabled");
    const Mat4 view=camera.view();
    const Mat4 projection=camera.projection();
    auto draw=[&](Renderer& target,const DrawCommand& command) {
        target.drawMesh(*command.mesh,command.model,view,projection,
                        command.material.get(),lights,0.2f,fog,camera.position,
                        command.wireframe,command.wireColor,spotLights,directionalLights,
                        command.shader.get());
    };

    unsigned requested=renderer.workerCount;
    if(requested==0)requested=std::min(16u,std::max(1u,std::thread::hardware_concurrency()));
    requested=std::min(requested,static_cast<unsigned>(std::max(1,renderer.framebuffer.height)));
    const bool callbacksSafe=std::all_of(commands.begin(),commands.end(),[](const DrawCommand& command) {
        return !command.shader||command.shader->threadSafe;
    });
    const std::uint64_t area=static_cast<std::uint64_t>(std::max(0,renderer.framebuffer.width))*
                             static_cast<std::uint64_t>(std::max(0,renderer.framebuffer.height));
    const bool parallel=requested>1&&commands.size()>=8&&area>=160000&&callbacksSafe;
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

    std::mutex errorMutex;
    std::exception_ptr failure;
    std::vector<std::shared_ptr<RenderDebug>> workerDiagnostics(requested);
    std::vector<std::jthread> workers;
    workers.reserve(requested);
    for(unsigned worker=0;worker<requested;++worker) {
        const int y0=static_cast<int>(static_cast<std::uint64_t>(renderer.framebuffer.height)*worker/requested);
        const int y1=static_cast<int>(static_cast<std::uint64_t>(renderer.framebuffer.height)*(worker+1)/requested);
        const long long scissorRight=baseState.scissorTest?
            static_cast<long long>(baseState.scissor.x)+baseState.scissor.width:renderer.framebuffer.width;
        const long long scissorBottom=baseState.scissorTest?
            static_cast<long long>(baseState.scissor.y)+baseState.scissor.height:renderer.framebuffer.height;
        const int x0=static_cast<int>(std::clamp<long long>(baseState.scissorTest?baseState.scissor.x:0,0,renderer.framebuffer.width));
        const int x1=static_cast<int>(std::clamp<long long>(scissorRight,0,renderer.framebuffer.width));
        const int top=std::max(y0,static_cast<int>(std::clamp<long long>(baseState.scissorTest?baseState.scissor.y:0,0,renderer.framebuffer.height)));
        const int bottom=std::min(y1,static_cast<int>(std::clamp<long long>(scissorBottom,0,renderer.framebuffer.height)));
        if(x1<=x0||bottom<=top)continue;
        auto localDebug=std::make_shared<RenderDebug>();
        workerDiagnostics[worker]=localDebug;
        workers.emplace_back([&,localDebug,x0,x1,top,bottom] {
            try {
                Renderer target(renderer.framebuffer,localDebug,renderer.deviceToken);
                target.pipeline=baseState;
                target.workerCount=1;
                target.pipeline.scissorTest=true;
                target.pipeline.scissor={x0,top,x1-x0,bottom-top};
                const PipelineState stripeState=target.pipeline;
                for(const DrawCommand* command:opaque)draw(target,*command);
                for(const DrawCommand* command:transparent) {
                    target.pipeline=stripeState;
                    target.pipeline.depthWrite=false;
                    if(target.pipeline.blend==BlendMode::Opaque)target.pipeline.blend=BlendMode::Alpha;
                    draw(target,*command);
                }
            } catch(...) {
                std::lock_guard lock(errorMutex);
                if(!failure)failure=std::current_exception();
            }
        });
    }
    for(auto& worker:workers)if(worker.joinable())worker.join();
    if(renderer.diagnostics)for(const auto& workerDebug:workerDiagnostics)if(workerDebug) {
        const auto& source=workerDebug->statistics;
        auto& destination=renderer.diagnostics->statistics;
        destination.drawCalls+=source.drawCalls;
        destination.submittedTriangles+=source.submittedTriangles;
        destination.rasterizedFragments+=source.rasterizedFragments;
        destination.depthRejectedFragments+=source.depthRejectedFragments;
        destination.culledTriangles+=source.culledTriangles;
        for(const auto& message:workerDebug->messages)
            renderer.diagnostics->log(message.severity,message.subsystem,message.message);
    }
    if(failure)std::rethrow_exception(failure);
}

} // namespace aethergl
