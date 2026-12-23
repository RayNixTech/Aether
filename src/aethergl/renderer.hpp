#pragma once

#include "debug.hpp"
#include "types.hpp"

#include <atomic>
#include <memory>

namespace aethergl {

struct ShaderProgram;
struct DeviceToken;

enum class DepthCompare {
    Never,
    Less,
    LessEqual,
    Equal,
    GreaterEqual,
    Greater,
    Always
};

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
};

struct RenderPass {
    bool clearColor=true;
    bool clearDepth=true;
    Vec4 clearColorValue{0,0,0,1};
    float clearDepthValue=1.0f;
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
    unsigned workerCount=0; // 0 selects up to 16 hardware workers; 1 forces serial rendering.
    PipelineState pipeline{};
    void beginPass(const RenderPass& pass={});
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
};


} // namespace aethergl
