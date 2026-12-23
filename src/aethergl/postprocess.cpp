#include "renderer.hpp"
#include "renderer_detail.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace aethergl {
using namespace detail;
void Renderer::beginPass(const RenderPass& pass) {
    ensureActive();
    try {
    framebuffer.validate();
    if(pass.clearColor) {
        const Vec4 color=pass.clearColorValue;
        if(!std::isfinite(color.x)||!std::isfinite(color.y)||!std::isfinite(color.z)||
           !std::isfinite(color.w)||color.w<0||color.w>1)
            throw std::invalid_argument("invalid render pass clear color");
        if(pass.clearDepth)framebuffer.clearHDR(color,pass.clearDepthValue);
        else for(std::size_t i=0;i<framebuffer.hdrPixels.size();++i)storePixel(framebuffer,i,color);
    } else if(pass.clearDepth) {
        if(!std::isfinite(pass.clearDepthValue)||pass.clearDepthValue<0||pass.clearDepthValue>1)
            throw std::invalid_argument("invalid render pass clear depth");
        std::fill(framebuffer.depth.begin(),framebuffer.depth.end(),pass.clearDepthValue);
    }
    } catch(const std::exception& error) {
        if(diagnostics)diagnostics->error("render pass",error.what());
        throw;
    }
}

void Renderer::toneMap(float exposure) {
    ensureActive();
    if(exposure<0||!std::isfinite(exposure))throw std::invalid_argument("exposure must be non-negative");
    for(std::size_t i=0;i<framebuffer.hdrPixels.size();++i) {
        const Vec4 source=framebuffer.hdrPixels[i];
        auto map=[&](float value) {
            const float exposed=std::max(0.0f,value)*exposure;
            return exposed/(1.0f+exposed);
        };
        framebuffer.pixels[i]=Color::fromFloat({map(source.x),map(source.y),map(source.z),source.w});
    }
}
void Renderer::gammaCorrect(float gamma) {
    ensureActive();
    if(gamma<=0||!std::isfinite(gamma))throw std::invalid_argument("gamma must be positive");
    for(auto& c:framebuffer.pixels) { auto map=[&](float v){return static_cast<std::uint8_t>(std::lround(255*std::pow(v/255.0f,1/gamma)));}; c.r=map(c.r);c.g=map(c.g);c.b=map(c.b); }
}
void Renderer::resolve(float exposure,float gamma) {
    ensureActive();
    toneMap(exposure);
    gammaCorrect(gamma);
}
void Renderer::blur(int radius) {
    ensureActive();
    if(radius<0)throw std::invalid_argument("blur radius cannot be negative");
    if(radius==0)return;
    const auto source=framebuffer.hdrPixels;
    for(int y=0;y<framebuffer.height;++y)for(int x=0;x<framebuffer.width;++x){Vec4 sum{};int count=0;
        for(int oy=-radius;oy<=radius;++oy)for(int ox=-radius;ox<=radius;++ox){
            const int px=std::clamp(x+ox,0,framebuffer.width-1),py=std::clamp(y+oy,0,framebuffer.height-1);
            const Vec4 color=source[static_cast<std::size_t>(py*framebuffer.width+px)];
            sum=sum+color;++count;
        }
        const auto index=static_cast<std::size_t>(y*framebuffer.width+x);
        storePixel(framebuffer,index,sum*(1.0f/count));
    }
}

void Renderer::ambientOcclusion(int radius,float strength,float depthThreshold) {
    ensureActive();
    if(radius<1||radius>64||!std::isfinite(strength)||strength<0||strength>1||
       !std::isfinite(depthThreshold)||depthThreshold<0)
        throw std::invalid_argument("invalid ambient occlusion parameters");
    if(framebuffer.width<=0||framebuffer.height<=0||
       framebuffer.depth.size()!=static_cast<std::size_t>(framebuffer.width)*framebuffer.height||
       framebuffer.hdrPixels.size()!=framebuffer.depth.size())
        throw std::invalid_argument("framebuffer storage does not match dimensions");
    const auto source=framebuffer.hdrPixels;
    const auto depth=framebuffer.depth;
    for(int y=0;y<framebuffer.height;++y)for(int x=0;x<framebuffer.width;++x) {
        const auto index=static_cast<std::size_t>(y)*framebuffer.width+x;
        const float center=depth[index];
        if(center>=1.0f)continue;
        float occlusion=0;int samples=0;
        for(int oy=-radius;oy<=radius;++oy)for(int ox=-radius;ox<=radius;++ox) {
            if((ox==0&&oy==0)||ox*ox+oy*oy>radius*radius)continue;
            const int sx=x+ox,sy=y+oy;
            if(sx<0||sx>=framebuffer.width||sy<0||sy>=framebuffer.height)continue;
            const float neighbor=depth[static_cast<std::size_t>(sy)*framebuffer.width+sx];
            const float delta=center-neighbor-depthThreshold;
            if(delta>0)occlusion+=aether::clamp(delta/std::max(depthThreshold,0.001f),0,1);
            ++samples;
        }
        if(samples==0)continue;
        const float visibility=1.0f-strength*(occlusion/samples);
        storePixel(framebuffer,index,source[index]*visibility);
    }
}



} // namespace aethergl
