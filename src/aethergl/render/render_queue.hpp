#pragma once

#include "renderer.hpp"
#include <aethergl/shader.hpp>

#include <memory>
#include <unordered_map>
#include <vector>

namespace aethergl {

struct DrawCommand {
    std::shared_ptr<const Mesh> mesh;
    Mat4 model=Mat4::identity();
    std::shared_ptr<const Material> material;
    std::shared_ptr<const ShaderProgram> shader;
    bool wireframe=false;
    Color wireColor{20,24,36,255};
    bool transparent=false;
    std::vector<Mat4> instanceTransforms;
};

class RenderQueue {
public:
    void submit(std::shared_ptr<const Mesh> mesh,Mat4 model=Mat4::identity(),
                std::shared_ptr<const Material> material={},bool wireframe=false,
                Color wireColor={20,24,36,255},
                std::shared_ptr<const ShaderProgram> shader={});
    void submitInstances(std::shared_ptr<const Mesh> mesh,std::vector<Mat4> transforms,
                         std::shared_ptr<const Material> material={},bool wireframe=false,
                         Color wireColor={20,24,36,255},
                         std::shared_ptr<const ShaderProgram> shader={});
    void execute(Renderer& renderer,const Camera& camera,
                 const std::vector<PointLight>& lights={},const Fog* fog=nullptr,
                 const std::vector<SpotLight>& spotLights={},
                 const std::vector<DirectionalLight>& directionalLights={}) const;
    void reserve(std::size_t commandCount){commands.reserve(commandCount);expandedInstances.reserve(commandCount);textureAlphaCache.reserve(commandCount);}
    void clear() { commands.clear();expandedInstances.clear();textureAlphaCache.clear(); }
    std::size_t size() const { return commands.size(); }
    bool empty() const { return commands.empty(); }
    const std::vector<DrawCommand>& commandsView() const { return commands; }
private:
    std::vector<DrawCommand> commands;
    mutable std::vector<DrawCommand> expandedInstances;
    std::unordered_map<const Texture*,bool> textureAlphaCache;
};

} // namespace aethergl
