#include "renderer.hpp"
#include "renderer_detail.hpp"
#include <aethergl/shader.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <map>
#include <utility>

namespace aethergl {
using namespace detail;
namespace {
using ClipVertex=PreparedVertex;
struct ScreenVertex { float x=0,y=0,z=1,inverseW=1; Vec3 worldPosition,normal; Vec4 color; Vec2 uv; float fog=0; };
struct ClipPolygon { std::array<ClipVertex,12> vertices{}; std::size_t size=0; };

ClipVertex interpolate(const ClipVertex& a, const ClipVertex& b, float t) {
    return {a.position+(b.position-a.position)*t,
            a.worldPosition+(b.worldPosition-a.worldPosition)*t,
            a.normal+(b.normal-a.normal)*t,
            a.color+(b.color-a.color)*t,a.uv+(b.uv-a.uv)*t,
            a.fog+(b.fog-a.fog)*t};
}

float planeDistance(const Vec4& v, int plane) {
    switch (plane) {
        case 0: return v.x+v.w; case 1: return v.w-v.x;
        case 2: return v.y+v.w; case 3: return v.w-v.y;
        case 4: return v.z+v.w; default: return v.w-v.z;
    }
}

ClipPolygon clipPolygon(ClipPolygon polygon) {
    std::array<ClipVertex,12> output{};
    for (int plane=0; plane<6 && polygon.size>0; ++plane) {
        std::size_t outputSize=0;
        ClipVertex previous=polygon.vertices[polygon.size-1];
        float previousDistance=planeDistance(previous.position, plane);
        for (std::size_t index=0;index<polygon.size;++index) {
            const ClipVertex& current=polygon.vertices[index];
            const float currentDistance=planeDistance(current.position, plane);
            const bool previousInside=previousDistance>=0, currentInside=currentDistance>=0;
            if (previousInside != currentInside) {
                const float t=previousDistance/(previousDistance-currentDistance);
                if(outputSize<output.size())output[outputSize++]=interpolate(previous,current,t);
            }
            if(currentInside&&outputSize<output.size())output[outputSize++]=current;
            previous=current; previousDistance=currentDistance;
        }
        polygon.vertices=output;
        polygon.size=outputSize;
    }
    return polygon;
}

ScreenVertex toScreen(const ClipVertex& vertex, RectI viewport) {
    const float inverseW=1.0f/vertex.position.w;
    const float x=vertex.position.x*inverseW;
    const float y=vertex.position.y*inverseW;
    return {viewport.x+(x*0.5f+0.5f)*viewport.width,
            viewport.y+(1.0f-(y*0.5f+0.5f))*viewport.height,
            vertex.position.z*inverseW*0.5f+0.5f, inverseW,
            vertex.worldPosition,vertex.normal,vertex.color,vertex.uv,vertex.fog};
}

float edge(const ScreenVertex& a, const ScreenVertex& b, float x, float y) {
    return (x-a.x)*(b.y-a.y)-(y-a.y)*(b.x-a.x);
}

bool topLeftEdge(const ScreenVertex& a,const ScreenVertex& b) {
    const float dy=b.y-a.y,dx=b.x-a.x;
    return dy>0||(dy==0&&dx<0);
}

Vec3 multiply(Vec3 a,Vec3 b){return {a.x*b.x,a.y*b.y,a.z*b.z};}
Vec4 textureColorToLinear(Color color,const Texture& texture) {
    if(texture.colorSpace==Texture::ColorSpace::Linear)return color.toFloat();
    static const std::array<float,256> decode=[] {
        std::array<float,256> values{};
        for(std::size_t i=0;i<values.size();++i) {
            const float channel=static_cast<float>(i)/255.0f;
            values[i]=channel<=0.04045f?channel/12.92f:std::pow((channel+0.055f)/1.055f,2.4f);
        }
        return values;
    }();
    return {decode[color.r],decode[color.g],decode[color.b],static_cast<float>(color.a)/255.0f};
}

Vec3 brdf(Vec3 base,Vec3 normal,Vec3 view,Vec3 lightDirection,Vec3 radiance,
          float alpha2,float geometryK,float metallic,Vec3 legacySpecular) {
    constexpr float pi=3.14159265358979323846f;
    const float nDotL=std::max(0.0f,aether::dot(normal,lightDirection));
    const float nDotV=std::max(1e-5f,aether::dot(normal,view));
    if(nDotL<=0)return{};
    const Vec3 halfVector=aether::normalized(view+lightDirection);
    const float nDotH=std::max(0.0f,aether::dot(normal,halfVector));
    const float vDotH=std::max(0.0f,aether::dot(view,halfVector));
    const float denom=nDotH*nDotH*(alpha2-1.0f)+1.0f;
    const float distribution=alpha2/std::max(1e-7f,pi*denom*denom);
    const float geometryV=nDotV/(nDotV*(1.0f-geometryK)+geometryK);
    const float geometryL=nDotL/(nDotL*(1.0f-geometryK)+geometryK);
    const Vec3 f0=Vec3{0.04f,0.04f,0.04f}*(1.0f-metallic)+base*metallic+legacySpecular*(1.0f-metallic);
    const float fresnelBase=1.0f-vDotH;
    const float fresnelSquared=fresnelBase*fresnelBase;
    const float fresnelFactor=fresnelSquared*fresnelSquared*fresnelBase;
    const Vec3 fresnel=f0+(Vec3{1,1,1}-f0)*fresnelFactor;
    const Vec3 specular=fresnel*(distribution*geometryV*geometryL/std::max(1e-5f,4.0f*nDotV*nDotL));
    const Vec3 diffuse=multiply(Vec3{1,1,1}-fresnel,base)*((1.0f-metallic)/pi);
    return multiply(diffuse+specular,radiance)*nDotL;
}

float shadowVisibility(const DirectionalLight& light,Vec3 position) {
    if(!light.shadowMap)return 1.0f;
    const ShadowMap& map=*light.shadowMap;
    const Vec4 clip=map.lightViewProjection*Vec4(position,1);
    if(clip.w<=1e-8f)return 1.0f;
    const float nx=clip.x/clip.w,ny=clip.y/clip.w,nz=clip.z/clip.w*0.5f+0.5f;
    if(nx< -1||nx>1||ny< -1||ny>1||nz<0||nz>1)return 1.0f;
    const int x=std::clamp(static_cast<int>((nx*0.5f+0.5f)*map.width),0,map.width-1);
    const int y=std::clamp(static_cast<int>((1.0f-(ny*0.5f+0.5f))*map.height),0,map.height-1);
    float visibility=0;int samples=0;
    for(int oy=-1;oy<=1;++oy)for(int ox=-1;ox<=1;++ox) {
        const int sx=x+ox,sy=y+oy;
        if(sx<0||sx>=map.width||sy<0||sy>=map.height){visibility+=1;++samples;continue;}
        visibility+=nz-light.shadowBias<=map.depth[static_cast<std::size_t>(sy)*map.width+sx]?1.0f:0.0f;
        ++samples;
    }
    return visibility/samples;
}

struct PreparedSpotLight { Vec3 position,color,direction; float intensity=0,range=0,innerCos=0,outerCos=0; };
struct PreparedDirectionalLight { Vec3 direction,color; float intensity=0; const DirectionalLight* source=nullptr; };

Vec4 shade(Vec3 position, Vec3 normal, Vec4 base, Vec3 cameraPosition,
           const std::vector<PointLight>& pointLights,
           const std::vector<PreparedSpotLight>& spotLights,
           const std::vector<PreparedDirectionalLight>& directionalLights,float ambient,
           const Material& material,float alpha2,float geometryK,Vec3 emissionMap={1,1,1}) {
    Vec3 color=Vec3{base.x,base.y,base.z}*(ambient*(1.0f-material.metallic))+
               Vec3{material.emissive.x*emissionMap.x,material.emissive.y*emissionMap.y,material.emissive.z*emissionMap.z};
    const Vec3 baseRgb{base.x,base.y,base.z};
    const Vec3 view=aether::normalized(cameraPosition-position);
    auto apply=[&](Vec3 direction,Vec3 lightColor,float intensity,float attenuation,float visibility) {
        color+=brdf(baseRgb,normal,view,direction,lightColor*(intensity*attenuation*visibility),
                    alpha2,geometryK,material.metallic,material.specular);
    };
    for(const PreparedDirectionalLight& light:directionalLights)
        apply(light.direction,light.color,light.intensity,1.0f,shadowVisibility(*light.source,position));
    auto applyLocal=[&](Vec3 lightPosition, Vec3 lightColor, float intensity, float range,
                        Vec3 spotDirection, float innerCos, float outerCos, bool isSpot) {
        const Vec3 toLight=lightPosition-position;
        const float distance=aether::length(toLight);
        if (distance<=1e-8f || range<=0) return;
        const Vec3 direction=toLight/distance;
        const float rangeFade=std::max(0.0f,1.0f-(distance/range)*(distance/range));
        float attenuation=rangeFade*rangeFade;
        if (isSpot) {
            const float cone=aether::dot(-direction,spotDirection);
            const float t=aether::clamp((cone-outerCos)/(innerCos-outerCos),0,1);
            attenuation*=t*t*(3.0f-2.0f*t);
        }
        apply(direction,lightColor,intensity,attenuation,1.0f);
    };
    for (const auto& light:pointLights)
        applyLocal(light.position,light.color,light.intensity,light.range,{},1,0,false);
    for(const PreparedSpotLight& light:spotLights)
        applyLocal(light.position,light.color,light.intensity,light.range,
                   light.direction,light.innerCos,light.outerCos,true);
    return {color.x,color.y,color.z,aether::clamp(base.w,0,1)};
}

bool finiteMatrix(const Mat4& matrix) {
    return std::all_of(matrix.values.begin(),matrix.values.end(),[](float value){return std::isfinite(value);});
}
bool finiteShaderOutput(const ShaderVertexOutput& output) {
    const auto finite=[](float value){return std::isfinite(value);};
    return finite(output.clipPosition.x)&&finite(output.clipPosition.y)&&finite(output.clipPosition.z)&&finite(output.clipPosition.w)&&
           finite(output.worldPosition.x)&&finite(output.worldPosition.y)&&finite(output.worldPosition.z)&&
           finite(output.normal.x)&&finite(output.normal.y)&&finite(output.normal.z)&&
           finite(output.uv.x)&&finite(output.uv.y)&&finite(output.color.x)&&finite(output.color.y)&&
           finite(output.color.z)&&finite(output.color.w);
}

bool depthPass(float incoming,float stored,DepthCompare compare) {
    switch(compare) {
        case DepthCompare::Never:return false;
        case DepthCompare::Less:return incoming<stored;
        case DepthCompare::LessEqual:return incoming<=stored;
        case DepthCompare::Equal:return std::abs(incoming-stored)<=1e-6f;
        case DepthCompare::GreaterEqual:return incoming>=stored;
        case DepthCompare::Greater:return incoming>stored;
        case DepthCompare::Always:return true;
    }
    return false;
}

bool stencilPass(std::uint8_t reference,std::uint8_t stored,StencilCompare compare) {
    switch(compare) {
        case StencilCompare::Never:return false;
        case StencilCompare::Less:return reference<stored;
        case StencilCompare::LessEqual:return reference<=stored;
        case StencilCompare::Equal:return reference==stored;
        case StencilCompare::NotEqual:return reference!=stored;
        case StencilCompare::GreaterEqual:return reference>=stored;
        case StencilCompare::Greater:return reference>stored;
        case StencilCompare::Always:return true;
    }
    return false;
}

std::uint8_t applyStencilOp(StencilOp operation,std::uint8_t value,std::uint8_t reference) {
    switch(operation) {
        case StencilOp::Keep:return value;
        case StencilOp::Zero:return 0;
        case StencilOp::Replace:return reference;
        case StencilOp::IncrementClamp:return value==255?255:static_cast<std::uint8_t>(value+1);
        case StencilOp::DecrementClamp:return value==0?0:static_cast<std::uint8_t>(value-1);
        case StencilOp::Invert:return static_cast<std::uint8_t>(~value);
        case StencilOp::IncrementWrap:return static_cast<std::uint8_t>(value+1);
        case StencilOp::DecrementWrap:return static_cast<std::uint8_t>(value-1);
    }
    return value;
}


} // namespace

std::vector<detail::PreparedVertex> Renderer::prepareMeshVertices(const Mesh& mesh,const Mat4& model,
                        const Mat4& view,const Mat4& projection,const Material* material,
                        bool needsNormal,const Fog* fog,Vec3 cameraPosition,
                        const ShaderProgram* shader) const {
    Material active=material?*material:Material{};
    const aether::Mat3 normalsTransform=needsNormal?aether::inverseTranspose3x3(model):aether::Mat3{};
    const Mat4 worldViewProjection=projection*view*model;
    const bool needsWorldPosition=needsNormal||fog!=nullptr;
    std::vector<detail::PreparedVertex> vertices(mesh.positions.size());
    for(std::size_t i=0;i<mesh.positions.size();++i) {
        const Vec3 localPosition=mesh.positions[i];
        const Vec3 worldPosition=(fog!=nullptr||
                                  (needsWorldPosition&&!(shader&&shader->vertex)))?
            aether::transformPoint(model,localPosition):Vec3{};
        const Vec3 localNormal=i<mesh.normals.size()?mesh.normals[i]:Vec3{0,1,0};
        const Vec4 vertexColor=i<mesh.colors.size()?mesh.colors[i]:Vec4{1,1,1,1};
        const Vec4 baseColor{vertexColor.x*active.color.x,vertexColor.y*active.color.y,
                             vertexColor.z*active.color.z,vertexColor.w*active.color.w};
        const Vec2 uv=i<mesh.uvs.size()?mesh.uvs[i]:Vec2{};
        ShaderVertexOutput output;
        if(shader&&shader->vertex) {
            output=shader->vertex({localPosition,localNormal,uv,baseColor,model,view,projection},shader->uniforms);
        } else {
            output={worldViewProjection*Vec4(localPosition,1),worldPosition,
                    needsNormal?aether::normalized(normalsTransform*localNormal):Vec3{0,1,0},uv,baseColor};
        }
        if(!finiteShaderOutput(output))throw std::invalid_argument("shader vertex stage returned non-finite data");
        const float distance=fog?aether::length(worldPosition-cameraPosition):0;
        const float fogAmount=fog?aether::clamp((distance-fog->start)/(fog->end-fog->start),0,1):0;
        vertices[i]={output.clipPosition,output.worldPosition,output.normal,output.color,output.uv,fogAmount};
    }
    return vertices;
}

void Renderer::drawMesh(const Mesh& mesh,const Mat4& model,const Mat4& view,const Mat4& projection,
                        const Material* material,const std::vector<PointLight>& lights,float ambient,
                        const Fog* fog,Vec3 cameraPosition,bool wireframe,Color wireColor,
                        const std::vector<SpotLight>& spotLights,
                        const std::vector<DirectionalLight>& directionalLights,
                        const ShaderProgram* shader) {
    drawMeshPrepared(mesh,model,view,projection,material,lights,ambient,fog,cameraPosition,
                     wireframe,wireColor,spotLights,directionalLights,shader,false,nullptr);
}

void Renderer::drawMeshPrepared(const Mesh& mesh,const Mat4& model,const Mat4& view,const Mat4& projection,
                                const Material* material,const std::vector<PointLight>& lights,float ambient,
                                const Fog* fog,Vec3 cameraPosition,bool wireframe,Color wireColor,
                                const std::vector<SpotLight>& spotLights,
                                const std::vector<DirectionalLight>& directionalLights,
                                const ShaderProgram* shader,bool inputsValidated,
                                const std::vector<detail::PreparedVertex>* preparedVertices,
                                const std::vector<std::size_t>* triangleSelection,
                                bool preparedColorIsNeutral) {
    ensureActive();
    if(diagnostics)++diagnostics->statistics.drawCalls;
    try {
    const auto pixelCount=static_cast<std::size_t>(std::max(0,framebuffer.width))*
                          static_cast<std::size_t>(std::max(0,framebuffer.height));
    if(framebuffer.width<=0||framebuffer.height<=0||
       (framebuffer.hasHDR()?framebuffer.hdrPixels.size()!=pixelCount:!framebuffer.hdrPixels.empty())||
       framebuffer.pixels.size()!=pixelCount||framebuffer.depth.size()!=pixelCount)
        throw std::invalid_argument("framebuffer storage does not match dimensions");
    if(!inputsValidated)mesh.validate();
    if(diagnostics)diagnostics->statistics.submittedTriangles+=
        triangleSelection?triangleSelection->size():mesh.triangles.size();
    if(shader&&!inputsValidated)shader->validate();
    if(!finiteMatrix(model)||!finiteMatrix(view)||!finiteMatrix(projection)||
       !std::isfinite(cameraPosition.x)||!std::isfinite(cameraPosition.y)||!std::isfinite(cameraPosition.z)||
       !std::isfinite(ambient)||ambient<0)
        throw std::invalid_argument("invalid draw transform, camera position, or ambient light");
    constexpr float affineTolerance=1e-6f;
    if(std::abs(model.at(3,0))>affineTolerance||std::abs(model.at(3,1))>affineTolerance||
       std::abs(model.at(3,2))>affineTolerance||std::abs(model.at(3,3)-1.0f)>affineTolerance)
        throw std::invalid_argument("model transform must be affine");
    if(!inputsValidated) {
        for(const PointLight& light:lights)light.validate();
        for(const SpotLight& light:spotLights)light.validate();
        for(const DirectionalLight& light:directionalLights)light.validate();
        if(fog)fog->validate();
    }

    RectI viewport=pipeline.viewport;
    if(viewport.width==0&&viewport.height==0)viewport={0,0,framebuffer.width,framebuffer.height};
    else if(viewport.width<=0||viewport.height<=0)throw std::invalid_argument("viewport dimensions must both be positive");
    if(pipeline.scissorTest&&(pipeline.scissor.width<=0||pipeline.scissor.height<=0))
        throw std::invalid_argument("scissor dimensions must be positive when enabled");

    if (!mesh.materialIds.empty() && mesh.materialIds.size()==mesh.triangles.size() &&
        material==nullptr && !mesh.materials.empty()) {
        std::map<std::string,std::vector<std::size_t>> groups;
        for(std::size_t i=0;i<mesh.materialIds.size();++i)groups[mesh.materialIds[i]].push_back(i);
        std::vector<detail::PreparedVertex> groupedVertices;
        const bool canShareVertices=!shader||!shader->vertex;
        if(!preparedVertices&&canShareVertices) {
            const bool needsNormal=!lights.empty()||!spotLights.empty()||!directionalLights.empty()||
                (shader&&(shader->vertex||shader->fragment));
            groupedVertices=prepareMeshVertices(mesh,model,view,projection,nullptr,needsNormal,fog,cameraPosition,shader);
            preparedVertices=&groupedVertices;
        }
        for(const auto& [name,ids]:groups) {
            const auto found=mesh.materials.find(name);
            drawMeshPrepared(mesh,model,view,projection,found==mesh.materials.end()?nullptr:&found->second,
                             lights,ambient,fog,cameraPosition,wireframe,wireColor,spotLights,directionalLights,
                             shader,true,preparedVertices,&ids,canShareVertices&&preparedVertices!=nullptr);
        }
        return;
    }

    Material active=material?*material:Material{};
    if(!material)active.ambient=ambient;
    if(!inputsValidated)active.validate();
    const float roughnessSquared=active.roughness*active.roughness;
    const float brdfAlpha2=roughnessSquared*roughnessSquared;
    const float brdfGeometryK=(active.roughness+1.0f)*(active.roughness+1.0f)/8.0f;
    const bool lightingEnabled=!lights.empty()||!spotLights.empty()||!directionalLights.empty();
    const bool customFragment=shader&&static_cast<bool>(shader->fragment);
    const bool customVertex=shader&&static_cast<bool>(shader->vertex);
    const bool needsNormal=lightingEnabled||customFragment||customVertex;
    const bool needsWorldPositionPerFragment=lightingEnabled||customFragment;
    const bool needsUvPerFragment=customFragment||active.texture||active.normalTexture||active.emissionTexture;
    const bool constantVertexColor=mesh.colors.empty()&&!customVertex;
    const bool flatColorFastPath=!lightingEnabled&&!customFragment&&!customVertex&&!fog&&
        !active.texture&&!active.normalTexture&&!active.emissionTexture&&mesh.colors.empty();
    Vec4 flatColor{active.color.x*(active.ambient*(1.0f-active.metallic))+active.emissive.x,
                   active.color.y*(active.ambient*(1.0f-active.metallic))+active.emissive.y,
                   active.color.z*(active.ambient*(1.0f-active.metallic))+active.emissive.z,
                   aether::clamp(active.color.w,0,1)};
    if(active.alphaMode==AlphaMode::Opaque&&pipeline.blend!=BlendMode::Alpha)flatColor.w=1.0f;
    std::vector<PreparedSpotLight> preparedSpotLights;
    preparedSpotLights.reserve(spotLights.size());
    for(const SpotLight& light:spotLights)preparedSpotLights.push_back({light.position,light.color,
        aether::normalized(light.direction),light.intensity,light.range,
        std::cos(light.innerAngle*0.017453292519943295f),
        std::cos(light.outerAngle*0.017453292519943295f)});
    std::vector<PreparedDirectionalLight> preparedDirectionalLights;
    preparedDirectionalLights.reserve(directionalLights.size());
    for(const DirectionalLight& light:directionalLights)preparedDirectionalLights.push_back({
        aether::normalized(light.direction),light.color,light.intensity,&light});
    const Mat4 worldViewProjection=projection*view*model;
    if(!finiteMatrix(worldViewProjection))throw std::invalid_argument("draw transform overflowed the clip matrix");
    std::vector<detail::PreparedVertex> ownedVertices;
    if(!preparedVertices) {
        ownedVertices=prepareMeshVertices(mesh,model,view,projection,material,needsNormal,fog,cameraPosition,shader);
        preparedVertices=&ownedVertices;
    }
    if(preparedVertices->size()!=mesh.positions.size())throw std::invalid_argument("prepared vertex count does not match mesh");
    const auto& vertices=*preparedVertices;
    std::uint64_t culledTriangleCount=0,depthRejectedCount=0,rasterizedFragmentCount=0;
    const bool allowAvx2=cpuBackendMode==CpuBackendMode::Automatic&&cpuBackendSupportsAvx2();

    auto drawTriangle=[&](ScreenVertex a,ScreenVertex b,ScreenVertex c,const Material& mat) {
        float signedArea=edge(a,b,c.x,c.y);
        if(std::abs(signedArea)<1e-8f)return;
        // Screen-space Y grows downward, so a CCW face has positive edge area here.
        const bool frontFace=pipeline.frontFaceCounterClockwise?signedArea>0:signedArea<0;
        if((pipeline.cullMode==CullMode::Front&&frontFace)||
           (pipeline.cullMode==CullMode::Back&&!frontFace)) {
            ++culledTriangleCount;
            return;
        }
        if(signedArea<0){std::swap(b,c);signedArea=-signedArea;}
        const long long scissorRight=pipeline.scissorTest?static_cast<long long>(pipeline.scissor.x)+pipeline.scissor.width:framebuffer.width;
        const long long scissorBottom=pipeline.scissorTest?static_cast<long long>(pipeline.scissor.y)+pipeline.scissor.height:framebuffer.height;
        const int clipLeft=static_cast<int>(std::clamp<long long>(pipeline.scissorTest?pipeline.scissor.x:0,0,framebuffer.width));
        const int clipTop=static_cast<int>(std::clamp<long long>(pipeline.scissorTest?pipeline.scissor.y:0,0,framebuffer.height));
        const int clipRight=static_cast<int>(std::clamp<long long>(scissorRight,0,framebuffer.width));
        const int clipBottom=static_cast<int>(std::clamp<long long>(scissorBottom,0,framebuffer.height));
        if(clipRight<=clipLeft||clipBottom<=clipTop)return;
        const float triMinX=std::min({a.x,b.x,c.x}),triMaxX=std::max({a.x,b.x,c.x});
        const float triMinY=std::min({a.y,b.y,c.y}),triMaxY=std::max({a.y,b.y,c.y});
        if(triMaxX<clipLeft||triMinX>=clipRight||triMaxY<clipTop||triMinY>=clipBottom)return;
        const int minX=std::max(clipLeft,static_cast<int>(std::floor(std::max(triMinX,static_cast<float>(clipLeft)))));
        const int maxX=std::min(clipRight-1,static_cast<int>(std::ceil(std::min(triMaxX,static_cast<float>(clipRight-1)))));
        const int minY=std::max(clipTop,static_cast<int>(std::floor(std::max(triMinY,static_cast<float>(clipTop)))));
        const int maxY=std::min(clipBottom-1,static_cast<int>(std::ceil(std::min(triMaxY,static_cast<float>(clipBottom-1)))));
        const bool edge0TopLeft=topLeftEdge(b,c),edge1TopLeft=topLeftEdge(c,a),edge2TopLeft=topLeftEdge(a,b);
        constexpr std::int64_t subpixelScale=256;
        auto fixed=[](float value){return static_cast<std::int64_t>(std::llround(value*subpixelScale));};
        const std::int64_t ax=fixed(a.x),ay=fixed(a.y),bx=fixed(b.x),by=fixed(b.y),cx=fixed(c.x),cy=fixed(c.y);
        const std::int64_t fixedArea=(cx-ax)*(by-ay)-(cy-ay)*(bx-ax);
        if(fixedArea<=0)return;
        const float inverseArea=1.0f/static_cast<float>(fixedArea);
        const std::int64_t edge0StepX=(cy-by)*subpixelScale,edge0StepY=(bx-cx)*subpixelScale;
        const std::int64_t edge1StepX=(ay-cy)*subpixelScale,edge1StepY=(cx-ax)*subpixelScale;
        const std::int64_t edge2StepX=(by-ay)*subpixelScale,edge2StepY=(ax-bx)*subpixelScale;
        const std::int64_t firstX=static_cast<std::int64_t>(minX)*subpixelScale+subpixelScale/2;
        const std::int64_t firstY=static_cast<std::int64_t>(minY)*subpixelScale+subpixelScale/2;
        auto fixedEdge=[](std::int64_t x,std::int64_t y,std::int64_t x0,std::int64_t y0,std::int64_t x1,std::int64_t y1) {
            return (x-x0)*(y1-y0)-(y-y0)*(x1-x0);
        };
        const std::uint8_t maskedReference=static_cast<std::uint8_t>(pipeline.stencilReference&pipeline.stencilReadMask);
        std::int64_t rowE0=fixedEdge(firstX,firstY,bx,by,cx,cy);
        std::int64_t rowE1=fixedEdge(firstX,firstY,cx,cy,ax,ay);
        std::int64_t rowE2=fixedEdge(firstX,firstY,ax,ay,bx,by);
        const float screenDet=(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
        Vec2 uvDx{},uvDy{};
        if(std::abs(screenDet)>1e-12f) {
            const float du1=b.uv.x-a.uv.x,dv1=b.uv.y-a.uv.y,du2=c.uv.x-a.uv.x,dv2=c.uv.y-a.uv.y;
            uvDx={(du1*(c.y-a.y)-du2*(b.y-a.y))/screenDet,(dv1*(c.y-a.y)-dv2*(b.y-a.y))/screenDet};
            uvDy={(du2*(b.x-a.x)-du1*(c.x-a.x))/screenDet,(dv2*(b.x-a.x)-dv1*(c.x-a.x))/screenDet};
        }
        Vec3 tangent{1,0,0},bitangent{0,1,0};
        if(needsNormal&&mat.normalTexture) {
            const Vec3 p1=b.worldPosition-a.worldPosition,p2=c.worldPosition-a.worldPosition;
            const Vec2 t1=b.uv-a.uv,t2=c.uv-a.uv;
            const float uvDet=t1.x*t2.y-t1.y*t2.x;
            tangent=aether::normalized(std::abs(uvDet)>1e-10f?(p1*t2.y-p2*t1.y)/uvDet:Vec3{1,0,0});
            bitangent=aether::normalized(std::abs(uvDet)>1e-10f?(p2*t1.x-p1*t2.x)/uvDet:Vec3{0,1,0});
        }
        auto lodForTexture=[&](const Texture* texture) {
            if(!texture)return 0.0f;
            const float dx=std::sqrt(uvDx.x*uvDx.x*texture->width*texture->width+
                                     uvDx.y*uvDx.y*texture->height*texture->height);
            const float dy=std::sqrt(uvDy.x*uvDy.x*texture->width*texture->width+
                                     uvDy.y*uvDy.y*texture->height*texture->height);
            return std::log2(std::max(1.0f,std::max(dx,dy)));
        };
        const float baseTextureLod=lodForTexture(mat.texture.get());
        const float normalTextureLod=lodForTexture(mat.normalTexture.get());
        const float emissionTextureLod=lodForTexture(mat.emissionTexture.get());
        const bool finiteFlatColor=std::isfinite(flatColor.x)&&std::isfinite(flatColor.y)&&
                                   std::isfinite(flatColor.z)&&std::isfinite(flatColor.w);
        if(flatColorFastPath&&framebuffer.sampleCount==1&&!pipeline.stencilTest&&
           pipeline.blend==BlendMode::Opaque&&mat.alphaMode!=AlphaMode::Blend&&finiteFlatColor) {
            const AetherCpuFlatRasterInput input{
                framebuffer.hasHDR()?static_cast<void*>(framebuffer.hdrPixels.data()):nullptr,
                reinterpret_cast<std::uint8_t*>(framebuffer.pixels.data()),framebuffer.depth.data(),
                framebuffer.width,minX,maxX,minY,maxY,
                {rowE0,rowE1,rowE2},
                {edge0StepX,edge1StepX,edge2StepX},
                {edge0StepY,edge1StepY,edge2StepY},
                {edge0TopLeft?1:0,edge1TopLeft?1:0,edge2TopLeft?1:0},
                inverseArea,{a.z,b.z,c.z},
                {flatColor.x,flatColor.y,flatColor.z,flatColor.w},
                mat.alphaCutoff,framebuffer.hasHDR()?1:0,
                pipeline.depthTest?1:0,pipeline.depthWrite?1:0,
                static_cast<int>(pipeline.depthCompare),pipeline.colorWrite?1:0,
                mat.alphaMode==AlphaMode::Mask?1:0,allowAvx2?1:0};
            AetherCpuRasterStats stats{};
            aether_cpu_raster_flat_opaque(&input,&stats);
            rasterizedFragmentCount+=stats.rasterized_fragments;
            depthRejectedCount+=stats.depth_rejected_fragments;
            return;
        }
        for(int y=minY;y<=maxY;++y) {
            for(int blockX=minX;blockX<=maxX;) {
            const int blockEnd=static_cast<int>(std::min<long long>(static_cast<long long>(maxX)+1,
                                                                     static_cast<long long>(blockX)+8));
            const int blockSize=blockEnd-blockX;
            const auto offset=static_cast<std::int64_t>(blockX-minX);
            const std::int64_t blockE0=rowE0+edge0StepX*offset;
            const std::int64_t blockE1=rowE1+edge1StepX*offset;
            const std::int64_t blockE2=rowE2+edge2StepX*offset;
            if(framebuffer.sampleCount==1&&blockSize==8&&
               !aether_cpu_block_may_cover(blockE0,blockE1,blockE2,
                                           edge0StepX,edge1StepX,edge2StepX,
                                           edge0TopLeft,edge1TopLeft,edge2TopLeft,allowAvx2)) {
                blockX=blockEnd;
                continue;
            }
            std::int64_t e0=blockE0,e1=blockE1,e2=blockE2;
            for(int x=blockX;x<blockEnd;++x,e0+=edge0StepX,e1+=edge1StepX,e2+=edge2StepX) {
            std::array<bool,8> passingSamples;
            std::array<float,8> sampleDepths;
            unsigned passingSampleCount=0;
            for(unsigned sample=0;sample<framebuffer.sampleCount;++sample)passingSamples[sample]=false;
            static constexpr std::array<std::array<int,2>,8> sampleOffsets{{
                {{128,128}},{{64,64}},{{192,192}},{{96,32}},{{224,96}},{{32,160}},{{160,224}},{{64,192}}
            }};
            const auto index=static_cast<std::size_t>(y)*static_cast<std::size_t>(framebuffer.width)+
                             static_cast<std::size_t>(x);
            auto applyStencil=[&](unsigned sample,StencilOp operation) {
                const std::uint8_t oldValue=framebuffer.stencilAt(index,sample);
                const std::uint8_t operated=applyStencilOp(operation,oldValue,pipeline.stencilReference);
                const std::uint8_t mask=pipeline.stencilWriteMask;
                framebuffer.setStencil(index,sample,static_cast<std::uint8_t>((oldValue&static_cast<std::uint8_t>(~mask))|
                                                                             (operated&mask)));
            };
            for(unsigned sample=0;sample<framebuffer.sampleCount;++sample) {
                const std::int64_t sampleX=static_cast<std::int64_t>(x)*subpixelScale+sampleOffsets[sample][0];
                const std::int64_t sampleY=static_cast<std::int64_t>(y)*subpixelScale+sampleOffsets[sample][1];
                const std::int64_t sampleE0=framebuffer.sampleCount==1?e0:fixedEdge(sampleX,sampleY,bx,by,cx,cy);
                const std::int64_t sampleE1=framebuffer.sampleCount==1?e1:fixedEdge(sampleX,sampleY,cx,cy,ax,ay);
                const std::int64_t sampleE2=framebuffer.sampleCount==1?e2:fixedEdge(sampleX,sampleY,ax,ay,bx,by);
                if(sampleE0<0||(sampleE0==0&&!edge0TopLeft)||
                   sampleE1<0||(sampleE1==0&&!edge1TopLeft)||sampleE2<0||(sampleE2==0&&!edge2TopLeft))continue;
                const float sampleWa=static_cast<float>(sampleE0)*inverseArea;
                const float sampleWb=static_cast<float>(sampleE1)*inverseArea;
                const float sampleWc=static_cast<float>(sampleE2)*inverseArea;
                const float sampleZ=sampleWa*a.z+sampleWb*b.z+sampleWc*c.z;
                if(sampleZ<0||sampleZ>1)continue;
                if(pipeline.stencilTest) {
                    const std::uint8_t stored=static_cast<std::uint8_t>(framebuffer.stencilAt(index,sample)&pipeline.stencilReadMask);
                    if(!stencilPass(maskedReference,stored,pipeline.stencilCompare)) {
                        applyStencil(sample,pipeline.stencilFail);
                        continue;
                    }
                }
                if(pipeline.depthTest&&!depthPass(sampleZ,framebuffer.sampleDepthAt(index,sample),
                                                   pipeline.depthCompare)) {
                    ++depthRejectedCount;
                    if(pipeline.stencilTest)applyStencil(sample,pipeline.depthFail);
                    continue;
                }
                if(pipeline.stencilTest)applyStencil(sample,pipeline.stencilPass);
                passingSamples[sample]=true;
                sampleDepths[sample]=sampleZ;
                ++passingSampleCount;
            }
            if(passingSampleCount==0)continue;
            const float wa=static_cast<float>(e0)*inverseArea,wb=static_cast<float>(e1)*inverseArea,wc=static_cast<float>(e2)*inverseArea;
            const float z=wa*a.z+wb*b.z+wc*c.z;
            if(flatColorFastPath) {
                rasterizedFragmentCount+=passingSampleCount;
                if(mat.alphaMode==AlphaMode::Mask&&flatColor.w<mat.alphaCutoff)continue;
                for(unsigned sample=0;sample<framebuffer.sampleCount;++sample)if(passingSamples[sample]) {
                    if(pipeline.colorWrite) {
                        const Vec4 destination=framebuffer.sampleColorAt(index,sample);
                        Vec4 output=flatColor;
                        const BlendMode blend=mat.alphaMode==AlphaMode::Blend&&pipeline.blend==BlendMode::Opaque?
                            BlendMode::Alpha:pipeline.blend;
                        if(blend==BlendMode::Alpha)output=alphaOver(destination,flatColor);
                        else if(blend==BlendMode::Additive) {
                            output={destination.x+flatColor.x*flatColor.w,
                                    destination.y+flatColor.y*flatColor.w,
                                    destination.z+flatColor.z*flatColor.w,
                                    std::max(destination.w,flatColor.w)};
                        }
                        framebuffer.setSampleColor(index,sample,output);
                    }
                    if(pipeline.depthWrite)framebuffer.setSampleDepth(index,sample,sampleDepths[sample]);
                }
                continue;
            }
            const float denominator=wa*a.inverseW+wb*b.inverseW+wc*c.inverseW;
            if(denominator<=1e-12f)continue;
            const float inverseDenominator=1.0f/denominator;
            const float perspectiveA=wa*a.inverseW*inverseDenominator;
            const float perspectiveB=wb*b.inverseW*inverseDenominator;
            const float perspectiveC=wc*c.inverseW*inverseDenominator;
            rasterizedFragmentCount+=passingSampleCount;
            auto scalar=[&](float av,float bv,float cv) {
                return perspectiveA*av+perspectiveB*bv+perspectiveC*cv;
            };
            Vec3 worldPosition{};
            if(needsWorldPositionPerFragment)
                worldPosition={scalar(a.worldPosition.x,b.worldPosition.x,c.worldPosition.x),
                               scalar(a.worldPosition.y,b.worldPosition.y,c.worldPosition.y),
                               scalar(a.worldPosition.z,b.worldPosition.z,c.worldPosition.z)};
            Vec3 normal{0,1,0};
            if(needsNormal)normal=aether::normalized({scalar(a.normal.x,b.normal.x,c.normal.x),
                                                       scalar(a.normal.y,b.normal.y,c.normal.y),
                                                       scalar(a.normal.z,b.normal.z,c.normal.z)});
            Vec4 baseColor=constantVertexColor?
                (preparedColorIsNeutral?Vec4{1,1,1,1}:active.color):
                Vec4{scalar(a.color.x,b.color.x,c.color.x),scalar(a.color.y,b.color.y,c.color.y),
                     scalar(a.color.z,b.color.z,c.color.z),scalar(a.color.w,b.color.w,c.color.w)};
            if(preparedColorIsNeutral) {
                baseColor.x*=mat.color.x;baseColor.y*=mat.color.y;
                baseColor.z*=mat.color.z;baseColor.w*=mat.color.w;
            }
            const Vec2 uv=needsUvPerFragment?
                Vec2{scalar(a.uv.x,b.uv.x,c.uv.x),scalar(a.uv.y,b.uv.y,c.uv.y)}:Vec2{};
            if(mat.texture) {
                const Color texel=mat.texture->sample(uv,baseTextureLod,uvDx,uvDy);
                const Vec4 sample=textureColorToLinear(texel,*mat.texture);
                baseColor={baseColor.x*sample.x,baseColor.y*sample.y,baseColor.z*sample.z,baseColor.w*sample.w};
            }
            if(mat.alphaMode==AlphaMode::Opaque&&pipeline.blend!=BlendMode::Alpha)baseColor.w=1.0f;
            if(needsNormal&&mat.normalTexture) {
                const Vec4 mapped=mat.normalTexture->sample(uv,normalTextureLod,uvDx,uvDy).toFloat();
                const Vec3 tangentNormal=aether::normalized(Vec3{mapped.x*2-1,mapped.y*2-1,mapped.z*2-1});
                const Vec3 orthogonalTangent=aether::normalized(tangent-normal*aether::dot(normal,tangent));
                const float handedness=aether::dot(aether::cross(normal,orthogonalTangent),bitangent)<0?-1.0f:1.0f;
                normal=aether::normalized(orthogonalTangent*tangentNormal.x+
                    aether::cross(normal,orthogonalTangent)*(tangentNormal.y*handedness)+normal*tangentNormal.z);
            }
            Vec3 emissionMap{1,1,1};
            if(mat.emissionTexture) {
                const Vec4 emission=textureColorToLinear(
                    mat.emissionTexture->sample(uv,emissionTextureLod,uvDx,uvDy),*mat.emissionTexture);
                emissionMap={emission.x,emission.y,emission.z};
            }
            Vec4 color;
            const ShaderFragmentInput fragmentInput{worldPosition,normal,uv,baseColor,cameraPosition,z,
                shader?shader->descriptors.get():nullptr,uvDx,uvDy};
            if(shader&&shader->fragment) {
                color=shader->fragment(fragmentInput,shader->uniforms);
                if(!std::isfinite(color.x)||!std::isfinite(color.y)||!std::isfinite(color.z)||!std::isfinite(color.w))
                    throw std::invalid_argument("shader fragment stage returned a non-finite color");
            } else if(lightingEnabled) {
                color=shade(worldPosition,normal,baseColor,cameraPosition,lights,preparedSpotLights,
                            preparedDirectionalLights,active.ambient,active,brdfAlpha2,brdfGeometryK,emissionMap);
            } else {
                color={baseColor.x*(active.ambient*(1.0f-active.metallic))+active.emissive.x*emissionMap.x,
                       baseColor.y*(active.ambient*(1.0f-active.metallic))+active.emissive.y*emissionMap.y,
                       baseColor.z*(active.ambient*(1.0f-active.metallic))+active.emissive.z*emissionMap.z,
                       aether::clamp(baseColor.w,0,1)};
            }
            if(shader&&shader->discard&&shader->discard(color,fragmentInput,shader->uniforms))continue;
            if(fog) {
                const float amount=aether::clamp(scalar(a.fog,b.fog,c.fog),0,1);
                color.x=color.x*(1-amount)+fog->color.x*amount;
                color.y=color.y*(1-amount)+fog->color.y*amount;
                color.z=color.z*(1-amount)+fog->color.z*amount;
            }
            if(mat.alphaMode==AlphaMode::Mask) {
                if(color.w<mat.alphaCutoff)continue;
                color.w=1.0f;
            }
            color.w=aether::clamp(color.w,0,1);
            for(unsigned sample=0;sample<framebuffer.sampleCount;++sample)if(passingSamples[sample]) {
                if(pipeline.colorWrite) {
                    const Vec4 destination=framebuffer.sampleColorAt(index,sample);
                    Vec4 output=color;
                    const BlendMode blend=mat.alphaMode==AlphaMode::Blend&&pipeline.blend==BlendMode::Opaque?BlendMode::Alpha:pipeline.blend;
                    if(blend==BlendMode::Alpha)output=alphaOver(destination,color);
                    else if(blend==BlendMode::Additive) {
                        output={destination.x+color.x*color.w,destination.y+color.y*color.w,
                                destination.z+color.z*color.w,std::max(destination.w,color.w)};
                    }
                    framebuffer.setSampleColor(index,sample,output);
                }
                if(pipeline.depthWrite)framebuffer.setSampleDepth(index,sample,sampleDepths[sample]);
            }
            }
            blockX=blockEnd;
            }
            rowE0+=edge0StepY;rowE1+=edge1StepY;rowE2+=edge2StepY;
        }
    };

    auto drawIndexedTriangle=[&](const std::array<std::uint32_t,3>& triangle) {
        ClipPolygon polygon;
        polygon.vertices[0]=vertices[triangle[0]];polygon.vertices[1]=vertices[triangle[1]];polygon.vertices[2]=vertices[triangle[2]];polygon.size=3;
        polygon=clipPolygon(polygon);
        if(polygon.size<3)return;
        std::array<ScreenVertex,12> screen{};
        for(std::size_t i=0;i<polygon.size;++i)if(polygon.vertices[i].position.w<=1e-8f)return;
        for(std::size_t i=0;i<polygon.size;++i)screen[i]=toScreen(polygon.vertices[i],viewport);
        for(std::size_t i=1;i+1<polygon.size;++i) {
            drawTriangle(screen[0],screen[i],screen[i+1],active);
            if(wireframe) {
                line(static_cast<int>(screen[0].x),static_cast<int>(screen[0].y),
                     static_cast<int>(screen[i].x),static_cast<int>(screen[i].y),wireColor);
                line(static_cast<int>(screen[i].x),static_cast<int>(screen[i].y),
                     static_cast<int>(screen[i+1].x),static_cast<int>(screen[i+1].y),wireColor);
                line(static_cast<int>(screen[i+1].x),static_cast<int>(screen[i+1].y),
                     static_cast<int>(screen[0].x),static_cast<int>(screen[0].y),wireColor);
            }
        }
    };
    if(triangleSelection) {
        for(const auto triangleIndex:*triangleSelection)drawIndexedTriangle(mesh.triangles[triangleIndex]);
    } else {
        for(const auto& triangle:mesh.triangles)drawIndexedTriangle(triangle);
    }
    if(diagnostics) {
        diagnostics->statistics.culledTriangles+=culledTriangleCount;
        diagnostics->statistics.depthRejectedFragments+=depthRejectedCount;
        diagnostics->statistics.rasterizedFragments+=rasterizedFragmentCount;
    }
    } catch(const std::exception& error) {
        if(diagnostics)diagnostics->error("rasterizer",error.what());
        throw;
    }
}

void Renderer::renderShadowMap(const Mesh& mesh,const Mat4& model,ShadowMap& shadowMap) const {
    ensureActive();
    mesh.validate();shadowMap.validate();
    if(!finiteMatrix(model))throw std::invalid_argument("shadow caster model matrix must be finite");
    const Mat4 transform=shadowMap.lightViewProjection*model;
    if(!finiteMatrix(transform))throw std::invalid_argument("shadow transform overflowed");
    const RectI viewport{0,0,shadowMap.width,shadowMap.height};
    for(const auto& triangle:mesh.triangles) {
        ClipPolygon polygon;
        for(const auto index:triangle) {
            const Vec3 position=mesh.positions[index];
            polygon.vertices[polygon.size++]={transform*Vec4(position,1),{},{},{},{},0};
        }
        polygon=clipPolygon(polygon);
        if(polygon.size<3)continue;
        bool badW=false;for(std::size_t i=0;i<polygon.size;++i)if(polygon.vertices[i].position.w<=1e-8f)badW=true;
        if(badW)continue;
        std::array<ScreenVertex,12> screen{};
        for(std::size_t i=0;i<polygon.size;++i)screen[i]=toScreen(polygon.vertices[i],viewport);
        for(std::size_t fan=1;fan+1<polygon.size;++fan) {
            ScreenVertex a=screen[0],b=screen[fan],c=screen[fan+1];
            float area=edge(a,b,c.x,c.y);
            if(std::abs(area)<1e-8f)continue;
            if(area<0){std::swap(b,c);area=-area;}
            const int minX=std::max(0,static_cast<int>(std::floor(std::min({a.x,b.x,c.x}))));
            const int maxX=std::min(shadowMap.width-1,static_cast<int>(std::ceil(std::max({a.x,b.x,c.x}))));
            const int minY=std::max(0,static_cast<int>(std::floor(std::min({a.y,b.y,c.y}))));
            const int maxY=std::min(shadowMap.height-1,static_cast<int>(std::ceil(std::max({a.y,b.y,c.y}))));
            const bool tl0=topLeftEdge(b,c),tl1=topLeftEdge(c,a),tl2=topLeftEdge(a,b);
            for(int y=minY;y<=maxY;++y)for(int x=minX;x<=maxX;++x) {
                const float px=x+0.5f,py=y+0.5f;
                const float e0=edge(b,c,px,py),e1=edge(c,a,px,py),e2=edge(a,b,px,py);
                if(e0<0||(e0==0&&!tl0)||e1<0||(e1==0&&!tl1)||e2<0||(e2==0&&!tl2))continue;
                const float wa=e0/area,wb=e1/area,wc=e2/area;
                const float depth=wa*a.z+wb*b.z+wc*c.z;
                if(depth<0||depth>1)continue;
                const auto index=static_cast<std::size_t>(y)*shadowMap.width+x;
                if(depth<shadowMap.depth[index])shadowMap.depth[index]=depth;
            }
        }
    }
}

} // namespace aethergl
