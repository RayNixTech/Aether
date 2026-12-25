#include "renderer.hpp"
#include "renderer_detail.hpp"

#include <algorithm>
#include <array>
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
        else for(std::size_t i=0;i<framebuffer.pixels.size();++i)storePixel(framebuffer,i,color);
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
    for(std::size_t i=0;i<framebuffer.pixels.size();++i) {
        const Vec4 source=loadPixel(framebuffer,i);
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
    const int width=framebuffer.width,height=framebuffer.height;
    const auto pixelCount=framebuffer.pixels.size();
    const float inverseWindow=1.0f/static_cast<float>(2.0*radius+1.0);
    std::vector<Vec4> horizontal(pixelCount);
    for(int y=0;y<height;++y) {
        const auto row=static_cast<std::size_t>(y)*width;
        Vec4 sum{};
        if(width==1)sum=loadPixel(framebuffer,row)*static_cast<float>(2LL*radius+1);
        else {
            sum=loadPixel(framebuffer,row)*static_cast<float>(radius+1LL);
            const int interiorEnd=std::min(radius,width-2);
            for(int x=1;x<=interiorEnd;++x)sum=sum+loadPixel(framebuffer,row+static_cast<std::size_t>(x));
            const long long rightCopies=std::max(0LL,static_cast<long long>(radius)-width+2);
            if(rightCopies)sum=sum+loadPixel(framebuffer,row+static_cast<std::size_t>(width-1))*static_cast<float>(rightCopies);
        }
        horizontal[row]=sum*inverseWindow;
        for(int x=0;x+1<width;++x) {
            const int removeX=static_cast<int>(std::clamp<long long>(static_cast<long long>(x)-radius,0,width-1));
            const int addX=static_cast<int>(std::clamp<long long>(static_cast<long long>(x)+radius+1,0,width-1));
            sum=sum-loadPixel(framebuffer,row+static_cast<std::size_t>(removeX))+
                    loadPixel(framebuffer,row+static_cast<std::size_t>(addX));
            horizontal[row+static_cast<std::size_t>(x+1)]=sum*inverseWindow;
        }
    }
    for(int x=0;x<width;++x) {
        Vec4 sum{};
        if(height==1)sum=horizontal[static_cast<std::size_t>(x)]*static_cast<float>(2LL*radius+1);
        else {
            sum=horizontal[static_cast<std::size_t>(x)]*static_cast<float>(radius+1LL);
            const int interiorEnd=std::min(radius,height-2);
            for(int y=1;y<=interiorEnd;++y)sum=sum+horizontal[static_cast<std::size_t>(y)*width+x];
            const long long bottomCopies=std::max(0LL,static_cast<long long>(radius)-height+2);
            if(bottomCopies)sum=sum+horizontal[static_cast<std::size_t>(height-1)*width+x]*static_cast<float>(bottomCopies);
        }
        storePixel(framebuffer,static_cast<std::size_t>(x),sum*inverseWindow);
        for(int y=0;y+1<height;++y) {
            const int removeY=static_cast<int>(std::clamp<long long>(static_cast<long long>(y)-radius,0,height-1));
            const int addY=static_cast<int>(std::clamp<long long>(static_cast<long long>(y)+radius+1,0,height-1));
            sum=sum-horizontal[static_cast<std::size_t>(removeY)*width+x]+
                    horizontal[static_cast<std::size_t>(addY)*width+x];
            storePixel(framebuffer,static_cast<std::size_t>(y+1)*width+x,sum*inverseWindow);
        }
    }
}

void Renderer::ambientOcclusion(int radius,float strength,float depthThreshold) {
    ensureActive();
    if(radius<1||radius>64||!std::isfinite(strength)||strength<0||strength>1||
       !std::isfinite(depthThreshold)||depthThreshold<0)
        throw std::invalid_argument("invalid ambient occlusion parameters");
    if(framebuffer.width<=0||framebuffer.height<=0||
       framebuffer.depth.size()!=static_cast<std::size_t>(framebuffer.width)*framebuffer.height||
       (framebuffer.hasHDR()?framebuffer.hdrPixels.size()!=framebuffer.depth.size():
                             !framebuffer.hdrPixels.empty())||
       framebuffer.pixels.size()!=framebuffer.depth.size())
        throw std::invalid_argument("framebuffer storage does not match dimensions");
    const int diagonal=std::max(1,static_cast<int>(std::lround(radius*0.70710678f)));
    const std::array<std::array<int,2>,8> offsets{{{{radius,0}},{{-radius,0}},{{0,radius}},{{0,-radius}},
                                                   {{diagonal,diagonal}},{{diagonal,-diagonal}},
                                                   {{-diagonal,diagonal}},{{-diagonal,-diagonal}}}};
    for(int y=0;y<framebuffer.height;++y)for(int x=0;x<framebuffer.width;++x) {
        const auto index=static_cast<std::size_t>(y)*framebuffer.width+x;
        const float center=framebuffer.depth[index];
        if(center>=1.0f)continue;
        float occlusion=0;int samples=0;
        for(const auto& offset:offsets) {
            const int ox=offset[0],oy=offset[1];
            const int sx=x+ox,sy=y+oy;
            if(sx<0||sx>=framebuffer.width||sy<0||sy>=framebuffer.height)continue;
            const float neighbor=framebuffer.depth[static_cast<std::size_t>(sy)*framebuffer.width+sx];
            const float delta=center-neighbor-depthThreshold;
            if(delta>0)occlusion+=aether::clamp(delta/std::max(depthThreshold,0.001f),0,1);
            ++samples;
        }
        if(samples==0)continue;
        const float visibility=1.0f-strength*(occlusion/samples);
        storePixel(framebuffer,index,loadPixel(framebuffer,index)*visibility);
    }
}



} // namespace aethergl
