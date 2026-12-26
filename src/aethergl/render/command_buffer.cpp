#include "command_buffer.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <optional>
#include <utility>

namespace aethergl {
namespace {
struct PipelineRestore {
    Renderer& renderer;
    PipelineState state;
    ~PipelineRestore(){renderer.pipeline=state;}
};

std::size_t formatSize(VertexFormat format) {
    switch(format) {
        case VertexFormat::Float2:return sizeof(float)*2;
        case VertexFormat::Float3:return sizeof(float)*3;
        case VertexFormat::Float4:return sizeof(float)*4;
    }
    throw std::invalid_argument("invalid vertex attribute format");
}

std::size_t formatComponents(VertexFormat format) {
    return formatSize(format)/sizeof(float);
}
}

void VertexLayout::validate() const {
    if(stride==0) {
        if(!attributes.empty())throw std::invalid_argument("vertex layout attributes require a positive stride");
        return;
    }
    if(attributes.empty())throw std::invalid_argument("vertex layout needs at least one attribute");
    bool hasPosition=false;
    std::vector<VertexSemantic> semantics;
    for(const VertexAttribute& attribute:attributes) {
        if(std::find(semantics.begin(),semantics.end(),attribute.semantic)!=semantics.end())
            throw std::invalid_argument("vertex layout contains a duplicate semantic");
        semantics.push_back(attribute.semantic);
        const std::size_t size=formatSize(attribute.format);
        if(attribute.offset>stride||size>stride-attribute.offset)
            throw std::invalid_argument("vertex attribute exceeds its stride");
        if(attribute.semantic==VertexSemantic::Position) {
            if(attribute.format!=VertexFormat::Float3)throw std::invalid_argument("position attribute must use float3");
            hasPosition=true;
        } else if(attribute.semantic==VertexSemantic::Normal&&attribute.format!=VertexFormat::Float3)
            throw std::invalid_argument("normal attribute must use float3");
        else if(attribute.semantic==VertexSemantic::TexCoord0&&attribute.format!=VertexFormat::Float2)
            throw std::invalid_argument("texture coordinate attribute must use float2");
        else if(attribute.semantic==VertexSemantic::Color0&&attribute.format!=VertexFormat::Float4)
            throw std::invalid_argument("color attribute must use float4");
    }
    if(!hasPosition)throw std::invalid_argument("vertex layout needs a position attribute");
}

void GraphicsPipeline::validate() const {
    vertexLayout.validate();
    if(shader)shader->validate();
    if(state.viewport.width<0||state.viewport.height<0||
       ((state.viewport.width==0)!=(state.viewport.height==0)))
        throw std::invalid_argument("graphics pipeline viewport dimensions must both be zero or positive");
    if(state.scissorTest&&(state.scissor.width<=0||state.scissor.height<=0))
        throw std::invalid_argument("graphics pipeline scissor dimensions must be positive");
}

void CommandBuffer::beginPass(RenderPass pass) {
    if(passOpen)throw std::logic_error("command buffer render pass is already open");
    commands.emplace_back(BeginPass{pass});
    passOpen=true;pipelineBound=false;
}
void CommandBuffer::bindPipeline(GraphicsPipeline pipeline) {
    if(!passOpen)throw std::logic_error("graphics pipeline must be bound inside a render pass");
    pipeline.validate();
    commands.emplace_back(BindPipeline{std::move(pipeline)});
    pipelineBound=true;
}
void CommandBuffer::draw(std::shared_ptr<const Mesh> mesh,Mat4 model,
                         std::shared_ptr<const Material> material,bool wireframe,Color wireColor) {
    if(!passOpen||!pipelineBound)throw std::logic_error("draw requires an open pass and a bound graphics pipeline");
    if(!mesh)throw std::invalid_argument("command buffer cannot draw a null mesh");
    commands.emplace_back(Draw{std::move(mesh),{},{},0,model,std::move(material),wireframe,wireColor});
}
void CommandBuffer::drawIndexed(std::shared_ptr<const Buffer> vertices,std::shared_ptr<const Buffer> indices,
                               std::uint32_t indexCount,Mat4 model,
                               std::shared_ptr<const Material> material,bool wireframe,Color wireColor) {
    if(!passOpen||!pipelineBound)throw std::logic_error("draw requires an open pass and a bound graphics pipeline");
    if(!vertices||!indices)throw std::invalid_argument("indexed draw needs vertex and index buffers");
    if(!hasUsage(vertices->usage(),BufferUsage::Vertex)||!hasUsage(indices->usage(),BufferUsage::Index))
        throw std::invalid_argument("indexed draw buffers have incompatible usage");
    if(indexCount==0||indexCount%3!=0||indexCount>indices->size()/sizeof(std::uint32_t))
        throw std::invalid_argument("indexed draw needs a valid triangle index range");
    commands.emplace_back(Draw{{},std::move(vertices),std::move(indices),indexCount,
                                model,std::move(material),wireframe,wireColor});
}
void CommandBuffer::endPass() {
    if(!passOpen)throw std::logic_error("command buffer has no open render pass");
    commands.emplace_back(EndPass{});
    passOpen=false;pipelineBound=false;
}
void CommandBuffer::reset() {
    if(passOpen)throw std::logic_error("cannot reset a command buffer with an open render pass");
    commands.clear();pipelineBound=false;
}
void CommandBuffer::execute(Renderer& renderer,const Camera& camera,
                            const std::vector<PointLight>& lights,const Fog* fog,
                            const std::vector<SpotLight>& spotLights,
                            const std::vector<DirectionalLight>& directionalLights) const {
    renderer.ensureActive();
    if(passOpen)throw std::logic_error("cannot execute a command buffer with an open render pass");
    PipelineRestore restore{renderer,renderer.pipeline};
    const Mat4 view=camera.view(),projection=camera.projection();
    std::shared_ptr<const ShaderProgram> activeShader;
    VertexLayout activeVertexLayout;
    std::optional<RenderPass> activePass;
    for(const Command& command:commands) {
        if(const auto* begin=std::get_if<BeginPass>(&command)) {
            renderer.beginPass(begin->pass);activePass=begin->pass;activeShader.reset();
        } else if(const auto* bind=std::get_if<BindPipeline>(&command)) {
            renderer.pipeline=bind->pipeline.state;activeShader=bind->pipeline.shader;
            activeVertexLayout=bind->pipeline.vertexLayout;
        }
        else if(const auto* draw=std::get_if<Draw>(&command)) {
            std::shared_ptr<const Mesh> mesh=draw->mesh;
            if(!mesh) {
                activeVertexLayout.validate();
                const auto vertexBytes=draw->vertices->bytes();
                const auto indexBytes=draw->indices->bytes();
                if(activeVertexLayout.stride==0||vertexBytes.size()%activeVertexLayout.stride!=0)
                    throw std::invalid_argument("vertex buffer size does not match the active layout");
                const std::size_t vertexCount=vertexBytes.size()/activeVertexLayout.stride;
                auto decoded=std::make_shared<Mesh>();
                decoded->positions.resize(vertexCount);
                auto readAttribute=[&](std::size_t vertex,const VertexAttribute& attribute) {
                    std::array<float,4> values{};
                    const std::size_t offset=vertex*activeVertexLayout.stride+attribute.offset;
                    std::memcpy(values.data(),vertexBytes.data()+offset,formatSize(attribute.format));
                    return values;
                };
                for(const VertexAttribute& attribute:activeVertexLayout.attributes) {
                    if(attribute.semantic==VertexSemantic::Normal)decoded->normals.resize(vertexCount);
                    if(attribute.semantic==VertexSemantic::TexCoord0)decoded->uvs.resize(vertexCount);
                    if(attribute.semantic==VertexSemantic::Color0)decoded->colors.resize(vertexCount);
                }
                for(std::size_t vertex=0;vertex<vertexCount;++vertex)for(const VertexAttribute& attribute:activeVertexLayout.attributes) {
                    const auto values=readAttribute(vertex,attribute);
                    switch(attribute.semantic) {
                        case VertexSemantic::Position:decoded->positions[vertex]={values[0],values[1],values[2]};break;
                        case VertexSemantic::Normal:decoded->normals[vertex]={values[0],values[1],values[2]};break;
                        case VertexSemantic::TexCoord0:decoded->uvs[vertex]={values[0],values[1]};break;
                        case VertexSemantic::Color0:decoded->colors[vertex]={values[0],values[1],values[2],values[3]};break;
                    }
                }
                decoded->triangles.resize(draw->indexCount/3);
                for(std::size_t i=0;i<draw->indexCount;++i) {
                    std::uint32_t index=0;
                    std::memcpy(&index,indexBytes.data()+i*sizeof(index),sizeof(index));
                    if(index>=vertexCount)throw std::out_of_range("index buffer references a missing vertex");
                    decoded->triangles[i/3][i%3]=index;
                }
                decoded->validate();mesh=std::move(decoded);
            }
            renderer.drawMesh(*mesh,draw->model,view,projection,draw->material.get(),lights,
                              0.2f,fog,camera.position,draw->wireframe,draw->wireColor,
                              spotLights,directionalLights,activeShader.get());
        } else {
            renderer.endPass(*activePass);
            renderer.framebuffer.resolveSamples();activeShader.reset();
            activePass.reset();
        }
    }
}

} // namespace aethergl