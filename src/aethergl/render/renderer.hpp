#pragma once

#include <aethergl/debug.hpp>
#include <aethergl/types.hpp>

#include <atomic>
#include <memory>

namespace aethergl {

struct ShaderProgram;
struct DeviceToken;
namespace detail { struct PreparedVertex; }

enum class DepthCompare {
    Never,
    Less,
    LessEqual,
    Equal,
    GreaterEqual,
    Greater,
    Always
};

enum class StencilCompare { Never, Less, LessEqual, Equal, NotEqual, GreaterEqual, Greater, Always };
enum class StencilOp { Keep, Zero, Replace, IncrementClamp, DecrementClamp, Invert, IncrementWrap, DecrementWrap };
enum class AttachmentLoadOp { Load, Clear, DontCare };
enum class AttachmentStoreOp { Store, DontCare };

enum class CullMode {
    None,
    Front,
    Back
};

enum class BlendMode {
    Opaque,
    Alpha,
    Additive
};

enum class CpuBackendMode {
    Automatic,
    Scalar
};

bool cpuBackendSupportsAvx2() noexcept;

struct RectI { int x=0,y=0,width=0,height=0; };

struct PipelineState {
    bool depthTest=true;
    bool depthWrite=true;
    bool colorWrite=true;
    DepthCompare depthCompare=DepthCompare::Less;
    CullMode cullMode=CullMode::None;
    bool frontFaceCounterClockwise=true;
    BlendMode blend=BlendMode::Opaque;
    RectI viewport{}; // A zero width or height uses the full framebuffer.
    bool scissorTest=false;
    RectI scissor{};
    bool stencilTest=false;
    StencilCompare stencilCompare=StencilCompare::Always;
    std::uint8_t stencilReference=0;
    std::uint8_t stencilReadMask=0xff;
    std::uint8_t stencilWriteMask=0xff;
    StencilOp stencilFail=StencilOp::Keep;
    StencilOp depthFail=StencilOp::Keep;
    StencilOp stencilPass=StencilOp::Keep;
};

struct RenderPass {
    bool clearColor=true;
    bool clearDepth=true;
    Vec4 clearColorValue{0,0,0,1};
    float clearDepthValue=1.0f;
    bool clearStencil=true;
    std::uint8_t clearStencilValue=0;
    AttachmentLoadOp colorLoad=AttachmentLoadOp::Clear;
    AttachmentLoadOp depthLoad=AttachmentLoadOp::Clear;
    AttachmentLoadOp stencilLoad=AttachmentLoadOp::Clear;
    AttachmentStoreOp colorStore=AttachmentStoreOp::Store;
    AttachmentStoreOp depthStore=AttachmentStoreOp::Store;
    AttachmentStoreOp stencilStore=AttachmentStoreOp::Store;
};

struct Renderer {
    explicit Renderer(Framebuffer& target);
    Renderer(Framebuffer& target,std::shared_ptr<RenderDebug> debug,
             std::shared_ptr<DeviceToken> token={});
    Renderer(std::shared_ptr<Framebuffer> target,std::shared_ptr<RenderDebug> debug,
             std::shared_ptr<DeviceToken> token={});
    std::shared_ptr<Framebuffer> targetOwner;
    Framebuffer& framebuffer;
    std::shared_ptr<RenderDebug> diagnostics;
    std::shared_ptr<DeviceToken> deviceToken;
    std::vector<Vec4> blurScratch;
    unsigned workerCount=0; // 0 selects up to 16 hardware workers; 1 forces serial rendering.
    CpuBackendMode cpuBackendMode=CpuBackendMode::Automatic;
    bool sortOpaqueFrontToBack=true;
    PipelineState pipeline{};
    void beginPass(const RenderPass& pass={});
    void endPass(const RenderPass& pass={});
    void drawMesh(const Mesh& mesh, const Mat4& model=Mat4::identity(),
                  const Mat4& view=Mat4::identity(), const Mat4& projection=Mat4::identity(),
                  const Material* material=nullptr, const std::vector<PointLight>& lights={},
                  float ambient=0.2f, const Fog* fog=nullptr, Vec3 cameraPosition={},
                  bool wireframe=false, Color wireColor={20,24,36,255},
                  const std::vector<SpotLight>& spotLights={},
                  const std::vector<DirectionalLight>& directionalLights={},
                  const ShaderProgram* shader=nullptr);
    void renderShadowMap(const Mesh& mesh,const Mat4& model,ShadowMap& shadowMap) const;
    void rect(int x, int y, int width, int height, Color color);
    void line(int x0, int y0, int x1, int y1, Color color, int thickness=1);
    void circle(int x, int y, int radius, Color color, int segments=32);
    void drawTexture(const Texture& texture,int x,int y,int width,int height,Vec4 tint={1,1,1,1});
    void text(int x, int y, const std::string& value, Color color={255,255,255,255}, int scale=2);
    void toneMap(float exposure=1.0f);
    void gammaCorrect(float gamma=2.2f);
    void resolve(float exposure=1.0f,float gamma=2.2f);
    void blur(int radius=1);
    void ambientOcclusion(int radius=2,float strength=0.5f,float depthThreshold=0.02f);
    void ensureActive() const;
private:
    friend class RenderQueue;
    void drawMeshPrepared(const Mesh& mesh,const Mat4& model,const Mat4& view,const Mat4& projection,
                          const Material* material,const std::vector<PointLight>& lights,float ambient,
                          const Fog* fog,Vec3 cameraPosition,bool wireframe,Color wireColor,
                          const std::vector<SpotLight>& spotLights,
                          const std::vector<DirectionalLight>& directionalLights,
                          const ShaderProgram* shader,bool inputsValidated,
                          const std::vector<detail::PreparedVertex>* preparedVertices=nullptr,
                          const std::vector<std::size_t>* triangleSelection=nullptr,
                          bool preparedColorIsNeutral=false);
    std::vector<detail::PreparedVertex> prepareMeshVertices(const Mesh& mesh,const Mat4& model,
                          const Mat4& view,const Mat4& projection,const Material* material,
                          bool needsNormal,const Fog* fog,Vec3 cameraPosition,
                          const ShaderProgram* shader) const;
};


} // namespace aethergl
