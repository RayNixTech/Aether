#pragma once

#include <aether/math.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aethergl {
using aether::Mat4;
using aether::Vec2;
using aether::Vec3;
using aether::Vec4;

struct Color {
    std::uint8_t r=0, g=0, b=0, a=255;
    static Color fromFloat(Vec4 value);
    Vec4 toFloat() const;
};

enum class FramebufferMode {
    Compact,
    HDR
};

struct Framebuffer {
    int width=0, height=0;
    unsigned sampleCount=1;
    std::vector<Vec4> hdrPixels;
    std::vector<Color> pixels;
    std::vector<float> depth;
    std::vector<Vec4> multisampleHDRPixels;
    std::vector<Color> multisamplePixels;
    std::vector<float> multisampleDepth;
    std::vector<std::uint8_t> stencil;
    Framebuffer(int width, int height,FramebufferMode mode=FramebufferMode::HDR,unsigned samples=1);
    FramebufferMode mode() const noexcept { return storageMode; }
    bool hasHDR() const noexcept { return storageMode==FramebufferMode::HDR; }
    std::size_t memoryUsageBytes() const noexcept;
    static std::size_t estimateMemoryUsageBytes(int width,int height,FramebufferMode mode,
                                                unsigned samples);
    void clear(Color color={0,0,0,255}, float depthValue=1.0f);
    void clearHDR(Vec4 linearColor={0,0,0,1},float depthValue=1.0f);
    void resize(int newWidth, int newHeight);
    void validate() const;
    void setHDRPixel(int x,int y,Vec4 linearColor);
    Vec4 sampleColorAt(std::size_t pixelIndex,unsigned sample) const;
    void setSampleColor(std::size_t pixelIndex,unsigned sample,Vec4 linearColor);
    float sampleDepthAt(std::size_t pixelIndex,unsigned sample) const;
    void setSampleDepth(std::size_t pixelIndex,unsigned sample,float value);
    std::uint8_t stencilAt(std::size_t pixelIndex,unsigned sample) const;
    void setStencil(std::size_t pixelIndex,unsigned sample,std::uint8_t value);
    void clearStencil(std::uint8_t value=0);
    void resolveSamples();
    void savePPM(const std::filesystem::path& path) const;
    Color& pixel(int x, int y) {
        return pixels[static_cast<std::size_t>(y)*static_cast<std::size_t>(width)+static_cast<std::size_t>(x)];
    }
    const Color& pixel(int x, int y) const {
        return pixels[static_cast<std::size_t>(y)*static_cast<std::size_t>(width)+static_cast<std::size_t>(x)];
    }
private:
    FramebufferMode storageMode=FramebufferMode::HDR;
};

struct Texture {
    enum class Filter { Nearest, Bilinear, Trilinear, Anisotropic };
    enum class AddressMode { Repeat, Clamp, Mirror };
    enum class ColorSpace { Linear, SRGB };
    int width=0, height=0;
    std::vector<Color> pixels;
    std::vector<std::vector<Color>> mipmaps;
    Filter filter=Filter::Trilinear;
    AddressMode addressU=AddressMode::Repeat, addressV=AddressMode::Repeat;
    ColorSpace colorSpace=ColorSpace::SRGB;
    int maxAnisotropy=4;
    Texture() = default;
    Texture(int width, int height, std::vector<Color> data);
    void validate() const;
    void generateMipmaps();
    Color sample(Vec2 uv,float lod=0.0f,Vec2 uvDx={},Vec2 uvDy={}) const;
    Color sample(Vec2 uv,float lod,Vec2 uvDx,Vec2 uvDy,const struct SamplerState& sampler) const;
};

struct SamplerState {
    Texture::Filter filter=Texture::Filter::Trilinear;
    Texture::AddressMode addressU=Texture::AddressMode::Repeat;
    Texture::AddressMode addressV=Texture::AddressMode::Repeat;
    int maxAnisotropy=4;
    void validate() const;
};

enum class AlphaMode { Opaque, Mask, Blend };

struct Material {
    Vec4 color{1,1,1,1};
    Vec3 specular{0,0,0};
    Vec3 emissive{0,0,0};
    float shininess=24.0f;
    float ambient=0.2f;
    float roughness=0.5f;
    float metallic=0.0f;
    float alphaCutoff=0.5f;
    std::shared_ptr<Texture> texture;
    std::shared_ptr<Texture> normalTexture;
    std::shared_ptr<Texture> emissionTexture;
    std::filesystem::path texturePath;
    AlphaMode alphaMode=AlphaMode::Opaque;
    void validate() const;
};

struct Mesh {
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<Vec4> colors;
    std::vector<std::array<std::uint32_t,3>> triangles;
    std::vector<std::string> materialIds;
    std::map<std::string,Material> materials;
    void generateNormals();
    void validate() const;
    static Mesh cube(float size=1.0f);
};

struct PointLight {
    Vec3 position{};
    Vec3 color{1,1,1};
    float intensity=1.0f;
    float range=10.0f;
    void validate() const;
};
struct SpotLight : PointLight {
    Vec3 direction{0,-1,0};
    float innerAngle=18.0f, outerAngle=30.0f;
    void validate() const;
};
struct ShadowMap {
    int width=0,height=0;
    Mat4 lightViewProjection=Mat4::identity();
    std::vector<float> depth;
    ShadowMap()=default;
    ShadowMap(int width,int height);
    void resize(int newWidth,int newHeight);
    void clear(float value=1.0f);
    void validate() const;
};
struct DirectionalLight {
    Vec3 direction{0,1,0}; // Direction from a surface toward the light.
    Vec3 color{1,1,1};
    float intensity=1.0f;
    float shadowBias=0.001f;
    std::shared_ptr<ShadowMap> shadowMap;
    void validate() const;
};
struct Fog {
    Vec3 color{0.08f,0.10f,0.15f};
    float start=4.0f, end=20.0f;
    void validate() const;
};

struct Camera {
    Vec3 position{0,0,5};
    Vec3 target{0,0,0};
    Vec3 up{0,1,0};
    float fovY=1.04719755f;
    float aspect=16.0f/9.0f;
    float nearPlane=0.1f, farPlane=1000.0f;
    Mat4 view() const;
    Mat4 projection() const;
    void resize(int width, int height);
    void lookAt(Vec3 newTarget, Vec3 newUp={0,1,0});
};


} // namespace aethergl
