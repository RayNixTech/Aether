#include "render_device.hpp"

#include <stdexcept>
#include <utility>

namespace aethergl {
namespace {
Framebuffer& requireFramebuffer(const std::shared_ptr<Framebuffer>& framebuffer) {
    if(!framebuffer)throw std::invalid_argument("renderer needs a live render target");
    return *framebuffer;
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

RenderDevice::RenderDevice()
    :token(std::make_shared<DeviceToken>()),diagnostics(std::make_shared<RenderDebug>()),resourceManager(diagnostics) {
    diagnostics->info("device","CPU render device initialized");
}
RenderDevice::~RenderDevice(){shutdown();}
bool RenderDevice::active() const{return token->active.load();}
void RenderDevice::shutdown() {
    if(!token->active.exchange(false))return;
    resourceManager.clear();shaderSystem.clear();targets.clear();
    diagnostics->info("device","CPU render device shut down");
}
std::shared_ptr<RenderTarget> RenderDevice::createTarget(std::string name,int width,int height) {
    if(!active())throw std::runtime_error("cannot create a render target on a shut down device");
    if(name.empty())throw std::invalid_argument("render target name cannot be empty");
    if(targets.find(name)!=targets.end())throw std::invalid_argument("render target already exists: "+name);
    try {
        auto created=std::make_shared<RenderTarget>();
        created->name=std::move(name);created->framebuffer=std::make_shared<Framebuffer>(width,height);
        targets.emplace(created->name,created);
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
    const auto erased=targets.erase(name);
    if(erased)diagnostics->info("target","destroyed "+name);
    return erased!=0;
}
Renderer RenderDevice::createRenderer(const std::string& targetName) {
    if(!active())throw std::runtime_error("cannot create a renderer on a shut down device");
    auto found=target(targetName);
    if(!found) {
        diagnostics->error("target","render target not found: "+targetName);
        throw std::out_of_range("render target not found: "+targetName);
    }
    return Renderer(found->framebuffer,diagnostics,token);
}

} // namespace aethergl
