#pragma once

#include <aethergl/types.hpp>
#include <aethergl/shader.hpp>

#include <memory>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace aethergl {
struct Renderer;
class RenderQueue;
class MaterialHandle {
public:
    MaterialHandle()=default;
    MaterialHandle(Material value):value(std::make_shared<Material>(std::move(value))){}
    MaterialHandle& operator=(Material next){value=std::make_shared<Material>(std::move(next));return *this;}
    explicit operator bool() const{return static_cast<bool>(value);}
    Material* operator->(){return value.get();}
    const Material* operator->() const{return value.get();}
    Material& operator*(){return *value;}
    const Material& operator*() const{return *value;}
    std::shared_ptr<const Material> shared() const{return value;}
private:
    std::shared_ptr<Material> value;
};

struct Node : std::enable_shared_from_this<Node> {
    std::string name;
    std::shared_ptr<Mesh> mesh;
    MaterialHandle material;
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
    void save(const std::filesystem::path& path) const;
    static Scene load(const std::filesystem::path& path);
    void enqueue(RenderQueue& queue,bool wireframe=false,Color wireColor={20,24,36,255}) const;
    void render(Renderer& renderer, const Camera& camera,
                const std::vector<PointLight>& lights={}, const Fog* fog=nullptr,
                bool wireframe=false, const std::vector<SpotLight>& spotLights={},
                const std::vector<DirectionalLight>& directionalLights={}) const;
};


} // namespace aethergl
