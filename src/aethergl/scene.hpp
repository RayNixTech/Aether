#pragma once

#include "types.hpp"
#include "shader.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aethergl {
struct Renderer;
class RenderQueue;
struct Node : std::enable_shared_from_this<Node> {
    std::string name;
    std::shared_ptr<Mesh> mesh;
    std::optional<Material> material;
    std::shared_ptr<ShaderProgram> shader;
    Vec3 position{}, rotation{}, scale{1,1,1};
    std::weak_ptr<Node> parent;
    std::vector<std::shared_ptr<Node>> children;
    Mat4 localMatrix() const;
    Mat4 worldMatrix() const;
    std::shared_ptr<Node> add(std::shared_ptr<Node> child);
    void remove(const std::shared_ptr<Node>& child);
};

struct Scene {
    std::vector<std::shared_ptr<Node>> roots;
    std::shared_ptr<Node> add(std::shared_ptr<Node> node);
    void enqueue(RenderQueue& queue,bool wireframe=false,Color wireColor={20,24,36,255}) const;
    void render(Renderer& renderer, const Camera& camera,
                const std::vector<PointLight>& lights={}, const Fog* fog=nullptr,
                bool wireframe=false, const std::vector<SpotLight>& spotLights={},
                const std::vector<DirectionalLight>& directionalLights={}) const;
};


} // namespace aethergl
