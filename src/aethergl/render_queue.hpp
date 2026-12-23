#pragma once

#include "renderer.hpp"
#include "shader.hpp"

#include <memory>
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
};

class RenderQueue {
public:
    void submit(std::shared_ptr<const Mesh> mesh,Mat4 model=Mat4::identity(),
                std::shared_ptr<const Material> material={},bool wireframe=false,
                Color wireColor={20,24,36,255},
                std::shared_ptr<const ShaderProgram> shader={});
    void execute(Renderer& renderer,const Camera& camera,
                 const std::vector<PointLight>& lights={},const Fog* fog=nullptr,
                 const std::vector<SpotLight>& spotLights={},
                 const std::vector<DirectionalLight>& directionalLights={}) const;
    void clear() { commands.clear(); }
    std::size_t size() const { return commands.size(); }
    bool empty() const { return commands.empty(); }
    const std::vector<DrawCommand>& commandsView() const { return commands; }
private:
    std::vector<DrawCommand> commands;
};

} // namespace aethergl
