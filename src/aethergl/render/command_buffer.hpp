#pragma once

#include "renderer.hpp"
#include "resource_bindings.hpp"
#include <aethergl/shader.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace aethergl {

enum class VertexSemantic { Position, Normal, TexCoord0, Color0 };
enum class VertexFormat { Float2, Float3, Float4 };

struct VertexAttribute {
    VertexSemantic semantic=VertexSemantic::Position;
    VertexFormat format=VertexFormat::Float3;
    std::uint32_t offset=0;
};

struct VertexLayout {
    std::uint32_t stride=0;
    std::vector<VertexAttribute> attributes;
    void validate() const;
};

struct GraphicsPipeline {
    PipelineState state{};
    std::shared_ptr<const ShaderProgram> shader;
    VertexLayout vertexLayout{};
    void validate() const;
};

class CommandBuffer {
public:
    void beginPass(RenderPass pass={});
    void bindPipeline(GraphicsPipeline pipeline);
    void draw(std::shared_ptr<const Mesh> mesh,Mat4 model=Mat4::identity(),
              std::shared_ptr<const Material> material={},bool wireframe=false,
              Color wireColor={20,24,36,255});
    void drawIndexed(std::shared_ptr<const Buffer> vertices,std::shared_ptr<const Buffer> indices,
                     std::uint32_t indexCount,Mat4 model=Mat4::identity(),
                     std::shared_ptr<const Material> material={},bool wireframe=false,
                     Color wireColor={20,24,36,255});
    void endPass();
    void reset();
    void execute(Renderer& renderer,const Camera& camera,
                 const std::vector<PointLight>& lights={},const Fog* fog=nullptr,
                 const std::vector<SpotLight>& spotLights={},
                 const std::vector<DirectionalLight>& directionalLights={}) const;
    std::size_t size() const noexcept { return commands.size(); }
    bool empty() const noexcept { return commands.empty(); }

private:
    struct BeginPass { RenderPass pass; };
    struct BindPipeline { GraphicsPipeline pipeline; };
    struct Draw {
        std::shared_ptr<const Mesh> mesh;
        std::shared_ptr<const Buffer> vertices,indices;
        std::uint32_t indexCount=0;
        Mat4 model;
        std::shared_ptr<const Material> material;
        bool wireframe;
        Color wireColor;
    };
    struct EndPass {};
    using Command=std::variant<BeginPass,BindPipeline,Draw,EndPass>;
    std::vector<Command> commands;
    bool passOpen=false;
    bool pipelineBound=false;
};

} // namespace aethergl