#include "renderer.hpp"
#include "renderer_detail.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <thread>
#include <utility>

namespace aethergl {
using namespace detail;
namespace {
constexpr std::size_t parallelPixelThreshold=65536;

std::array<std::uint8_t,256> gammaLookup(float gamma) {
    std::array<std::uint8_t,256> lookup{};
    const float inverseGamma=1.0f/gamma;
    for(std::size_t value=0;value<lookup.size();++value) {
        const float normalized=static_cast<float>(value)/255.0f;
        lookup[value]=static_cast<std::uint8_t>(std::lround(255*std::pow(normalized,inverseGamma)));
    }
    return lookup;
}

unsigned effectiveWorkerCount(unsigned requested,std::size_t pixelCount) {
    const unsigned maxWorkers=std::min(16u,std::max(1u,std::thread::hardware_concurrency()));
    const unsigned configuredWorkers=requested==0?maxWorkers:std::min(requested,maxWorkers);
    const unsigned usefulWorkers=static_cast<unsigned>(
        std::max<std::size_t>(1,(pixelCount+parallelPixelThreshold-1)/parallelPixelThreshold));
    return std::min(configuredWorkers,usefulWorkers);
}

std::pair<std::size_t,std::size_t> workerRange(std::size_t count,unsigned worker,unsigned workers) {
    return {count*worker/workers,count*(worker+1)/workers};
}

template<class Work>
void dispatch(Work& work,std::size_t workItems,AetherCpuJob job) {
    if(work.workerCount>1&&workItems>=parallelPixelThreshold&&
       aether_cpu_parallel_run(work.workerCount,job,&work))
        return;
    work.workerCount=1;
    job(0,&work);
}

struct ResolvePixelsWork {
    Framebuffer& framebuffer;
    const std::array<std::uint8_t,256>& lookup;
    float exposure;
    unsigned workerCount;
};
void resolvePixels(unsigned worker,void* context) {
    auto& work=*static_cast<ResolvePixelsWork*>(context);
    const std::size_t pixelCount=work.framebuffer.pixels.size();
    const auto [begin,end]=workerRange(pixelCount,worker,work.workerCount);
    for(std::size_t i=begin;i<end;++i) {
        const Vec4 source=loadPixel(work.framebuffer,i);
        auto map=[&](float value) {
            const float exposed=std::max(0.0f,value)*work.exposure;
            return exposed/(1.0f+exposed);
        };
        Color color=Color::fromFloat({map(source.x),map(source.y),map(source.z),source.w});
        color.r=work.lookup[color.r];color.g=work.lookup[color.g];color.b=work.lookup[color.b];
        work.framebuffer.pixels[i]=color;
    }
}

struct ToneMapPixelsWork {
    Framebuffer& framebuffer;
    float exposure;
    unsigned workerCount=1;
};

void toneMapPixels(unsigned worker,void* context) {
    auto& work=*static_cast<ToneMapPixelsWork*>(context);
    const auto [begin,end]=workerRange(work.framebuffer.pixels.size(),worker,work.workerCount);
    for(std::size_t i=begin;i<end;++i) {
        const Vec4 source=loadPixel(work.framebuffer,i);
        auto map=[&](float value) {
            const float exposed=std::max(0.0f,value)*work.exposure;
            return exposed/(1.0f+exposed);
        };
        work.framebuffer.pixels[i]=Color::fromFloat({map(source.x),map(source.y),map(source.z),source.w});
    }
}

struct GammaPixelsWork {
    Framebuffer& framebuffer;
    const std::array<std::uint8_t,256>& lookup;
    unsigned workerCount=1;
};

void gammaPixels(unsigned worker,void* context) {
    auto& work=*static_cast<GammaPixelsWork*>(context);
    const auto [begin,end]=workerRange(work.framebuffer.pixels.size(),worker,work.workerCount);
    for(std::size_t i=begin;i<end;++i) {
        Color& color=work.framebuffer.pixels[i];
        color.r=work.lookup[color.r];
        color.g=work.lookup[color.g];
        color.b=work.lookup[color.b];
    }
}

struct BlurHorizontalWork {
    Framebuffer& framebuffer;
    std::vector<Vec4>& scratch;
    int radius;
    float inverseWindow;
    unsigned workerCount=1;
};

void blurHorizontal(unsigned worker,void* context) {
    auto& work=*static_cast<BlurHorizontalWork*>(context);
    const int width=work.framebuffer.width,height=work.framebuffer.height;
    const auto [beginY,endY]=workerRange(static_cast<std::size_t>(height),worker,work.workerCount);
    for(int y=static_cast<int>(beginY);y<static_cast<int>(endY);++y) {
        const auto row=static_cast<std::size_t>(y)*width;
        Vec4 sum{};
        if(width==1)sum=loadPixel(work.framebuffer,row)*static_cast<float>(2LL*work.radius+1);
        else {
            sum=loadPixel(work.framebuffer,row)*static_cast<float>(work.radius+1LL);
            const int interiorEnd=std::min(work.radius,width-2);
            for(int x=1;x<=interiorEnd;++x)sum=sum+loadPixel(work.framebuffer,row+static_cast<std::size_t>(x));
            const long long rightCopies=std::max(0LL,static_cast<long long>(work.radius)-width+2);
            if(rightCopies)sum=sum+loadPixel(work.framebuffer,row+static_cast<std::size_t>(width-1))*
                                     static_cast<float>(rightCopies);
        }
        work.scratch[row]=sum*work.inverseWindow;
        for(int x=0;x+1<width;++x) {
            const int removeX=static_cast<int>(std::clamp<long long>(
                static_cast<long long>(x)-work.radius,0,width-1));
            const int addX=static_cast<int>(std::clamp<long long>(
                static_cast<long long>(x)+work.radius+1,0,width-1));
            sum=sum-loadPixel(work.framebuffer,row+static_cast<std::size_t>(removeX))+
                    loadPixel(work.framebuffer,row+static_cast<std::size_t>(addX));
            work.scratch[row+static_cast<std::size_t>(x+1)]=sum*work.inverseWindow;
        }
    }
}

struct BlurVerticalWork {
    Framebuffer& framebuffer;
    const std::vector<Vec4>& scratch;
    int radius;
    float inverseWindow;
    unsigned workerCount=1;
};

void blurVertical(unsigned worker,void* context) {
    auto& work=*static_cast<BlurVerticalWork*>(context);
    const int width=work.framebuffer.width,height=work.framebuffer.height;
    const auto [beginX,endX]=workerRange(static_cast<std::size_t>(width),worker,work.workerCount);
    for(int x=static_cast<int>(beginX);x<static_cast<int>(endX);++x) {
        Vec4 sum{};
        if(height==1)sum=work.scratch[static_cast<std::size_t>(x)]*
                         static_cast<float>(2LL*work.radius+1);
        else {
            sum=work.scratch[static_cast<std::size_t>(x)]*static_cast<float>(work.radius+1LL);
            const int interiorEnd=std::min(work.radius,height-2);
            for(int y=1;y<=interiorEnd;++y)
                sum=sum+work.scratch[static_cast<std::size_t>(y)*width+x];
            const long long bottomCopies=std::max(0LL,static_cast<long long>(work.radius)-height+2);
            if(bottomCopies)
                sum=sum+work.scratch[static_cast<std::size_t>(height-1)*width+x]*
                         static_cast<float>(bottomCopies);
        }
        storePixel(work.framebuffer,static_cast<std::size_t>(x),sum*work.inverseWindow);
        for(int y=0;y+1<height;++y) {
            const int removeY=static_cast<int>(std::clamp<long long>(
                static_cast<long long>(y)-work.radius,0,height-1));
            const int addY=static_cast<int>(std::clamp<long long>(
                static_cast<long long>(y)+work.radius+1,0,height-1));
            sum=sum-work.scratch[static_cast<std::size_t>(removeY)*width+x]+
                    work.scratch[static_cast<std::size_t>(addY)*width+x];
            storePixel(work.framebuffer,static_cast<std::size_t>(y+1)*width+x,
                       sum*work.inverseWindow);
        }
    }
}

struct AmbientOcclusionWork {
    Framebuffer& framebuffer;
    const std::array<std::array<int,2>,8>& offsets;
    float strength;
    float depthThreshold;
    unsigned workerCount=1;
};

void ambientOcclusionPixels(unsigned worker,void* context) {
    auto& work=*static_cast<AmbientOcclusionWork*>(context);
    const int width=work.framebuffer.width,height=work.framebuffer.height;
    const std::size_t pixelCount=work.framebuffer.pixels.size();
    const auto [begin,end]=workerRange(pixelCount,worker,work.workerCount);
    for(std::size_t index=begin;index<end;++index) {
        const int x=static_cast<int>(index%static_cast<std::size_t>(width));
        const int y=static_cast<int>(index/static_cast<std::size_t>(width));
        const float center=work.framebuffer.depth[index];
        if(center>=1.0f)continue;
        float occlusion=0;
        int samples=0;
        for(const auto& offset:work.offsets) {
            const int sx=x+offset[0],sy=y+offset[1];
            if(sx<0||sx>=width||sy<0||sy>=height)continue;
            const float neighbor=work.framebuffer.depth[static_cast<std::size_t>(sy)*width+sx];
            const float delta=center-neighbor-work.depthThreshold;
            if(delta>0)
                occlusion+=aether::clamp(delta/std::max(work.depthThreshold,0.001f),0,1);
            ++samples;
        }
        if(samples==0)continue;
        const float visibility=1.0f-work.strength*(occlusion/samples);
        storePixel(work.framebuffer,index,loadPixel(work.framebuffer,index)*visibility);
    }
}
}

void Renderer::beginPass(const RenderPass& pass) {
    ensureActive();
    try {
    framebuffer.validate();
     const bool clearColor=pass.colorLoad==AttachmentLoadOp::Clear&&pass.clearColor;
     const bool clearDepth=pass.depthLoad==AttachmentLoadOp::Clear&&pass.clearDepth;
     const bool clearStencil=pass.stencilLoad==AttachmentLoadOp::Clear&&pass.clearStencil;
     if(pass.colorLoad!=AttachmentLoadOp::Load&&pass.colorLoad!=AttachmentLoadOp::Clear&&
         pass.colorLoad!=AttachmentLoadOp::DontCare)throw std::invalid_argument("invalid color attachment load operation");
     if(pass.depthLoad!=AttachmentLoadOp::Load&&pass.depthLoad!=AttachmentLoadOp::Clear&&
         pass.depthLoad!=AttachmentLoadOp::DontCare)throw std::invalid_argument("invalid depth attachment load operation");
     if(pass.stencilLoad!=AttachmentLoadOp::Load&&pass.stencilLoad!=AttachmentLoadOp::Clear&&
         pass.stencilLoad!=AttachmentLoadOp::DontCare)throw std::invalid_argument("invalid stencil attachment load operation");
     if(pass.colorLoad==AttachmentLoadOp::DontCare) {
        clearFramebufferColor(framebuffer,{},cpuBackendMode);
     } else if(clearColor) {
        const Vec4 color=pass.clearColorValue;
        if(!std::isfinite(color.x)||!std::isfinite(color.y)||!std::isfinite(color.z)||
           !std::isfinite(color.w)||color.w<0||color.w>1)
            throw std::invalid_argument("invalid render pass clear color");
        clearFramebufferColor(framebuffer,color,cpuBackendMode);
    }
    if(pass.depthLoad==AttachmentLoadOp::DontCare) {
        const bool allowAvx2=cpuBackendMode==CpuBackendMode::Automatic&&cpuBackendSupportsAvx2();
        aether_cpu_fill_f32_mode(framebuffer.depth.data(),framebuffer.depth.size(),1.0f,allowAvx2);
        if(framebuffer.sampleCount>1)
            aether_cpu_fill_f32_mode(framebuffer.multisampleDepth.data(),
                                     framebuffer.multisampleDepth.size(),1.0f,allowAvx2);
    } else if(clearDepth) {
        if(!std::isfinite(pass.clearDepthValue)||pass.clearDepthValue<0||pass.clearDepthValue>1)
            throw std::invalid_argument("invalid render pass clear depth");
        const bool allowAvx2=cpuBackendMode==CpuBackendMode::Automatic&&cpuBackendSupportsAvx2();
        aether_cpu_fill_f32_mode(framebuffer.depth.data(),framebuffer.depth.size(),
                                 pass.clearDepthValue,allowAvx2);
        if(framebuffer.sampleCount>1)
            aether_cpu_fill_f32_mode(framebuffer.multisampleDepth.data(),
                                     framebuffer.multisampleDepth.size(),pass.clearDepthValue,allowAvx2);
    }
    if(pass.stencilLoad==AttachmentLoadOp::DontCare)framebuffer.clearStencil();
    else if(clearStencil)framebuffer.clearStencil(pass.clearStencilValue);
    } catch(const std::exception& error) {
        if(diagnostics)diagnostics->error("render pass",error.what());
        throw;
    }
}

void Renderer::endPass(const RenderPass& pass) {
    ensureActive();
    const auto validStore=[](AttachmentStoreOp operation) {
        return operation==AttachmentStoreOp::Store||operation==AttachmentStoreOp::DontCare;
    };
    if(!validStore(pass.colorStore)||!validStore(pass.depthStore)||!validStore(pass.stencilStore))
        throw std::invalid_argument("invalid attachment store operation");
    if(pass.colorStore==AttachmentStoreOp::DontCare)
        clearFramebufferColor(framebuffer,{},cpuBackendMode);
    if(pass.depthStore==AttachmentStoreOp::DontCare) {
        const bool allowAvx2=cpuBackendMode==CpuBackendMode::Automatic&&cpuBackendSupportsAvx2();
        aether_cpu_fill_f32_mode(framebuffer.depth.data(),framebuffer.depth.size(),1.0f,allowAvx2);
        if(framebuffer.sampleCount>1)
            aether_cpu_fill_f32_mode(framebuffer.multisampleDepth.data(),
                                     framebuffer.multisampleDepth.size(),1.0f,allowAvx2);
    }
    if(pass.stencilStore==AttachmentStoreOp::DontCare)framebuffer.clearStencil();
}

void Renderer::toneMap(float exposure) {
    ensureActive();
    if(exposure<0||!std::isfinite(exposure))throw std::invalid_argument("exposure must be non-negative");
    framebuffer.resolveSamples();
    ToneMapPixelsWork work{framebuffer,exposure,effectiveWorkerCount(workerCount,framebuffer.pixels.size())};
    dispatch(work,framebuffer.pixels.size(),toneMapPixels);
}
void Renderer::gammaCorrect(float gamma) {
    ensureActive();
    if(gamma<=0||!std::isfinite(gamma))throw std::invalid_argument("gamma must be positive");
    const auto lookup=gammaLookup(gamma);
    GammaPixelsWork work{framebuffer,lookup,effectiveWorkerCount(workerCount,framebuffer.pixels.size())};
    dispatch(work,framebuffer.pixels.size(),gammaPixels);
}
void Renderer::resolve(float exposure,float gamma) {
    ensureActive();
    if(exposure<0||!std::isfinite(exposure))throw std::invalid_argument("exposure must be non-negative");
    if(gamma<=0||!std::isfinite(gamma))throw std::invalid_argument("gamma must be positive");
    framebuffer.resolveSamples();
    const auto lookup=gammaLookup(gamma);
    const std::size_t pixelCount=framebuffer.pixels.size();
    ResolvePixelsWork work{framebuffer,lookup,exposure,effectiveWorkerCount(workerCount,pixelCount)};
    dispatch(work,pixelCount,resolvePixels);
}
void Renderer::blur(int radius) {
    ensureActive();
    if(radius<0)throw std::invalid_argument("blur radius cannot be negative");
    if(radius==0)return;
    framebuffer.validate();
    const int width=framebuffer.width,height=framebuffer.height;
    const auto pixelCount=framebuffer.pixels.size();
    const float inverseWindow=1.0f/static_cast<float>(2.0*radius+1.0);
    if(blurScratch.size()!=pixelCount)blurScratch.resize(pixelCount);
    const unsigned selectedWorkers=effectiveWorkerCount(workerCount,pixelCount);
    BlurHorizontalWork horizontal{framebuffer,blurScratch,radius,inverseWindow,
                                  std::min(selectedWorkers,static_cast<unsigned>(height))};
    dispatch(horizontal,pixelCount,blurHorizontal);
    BlurVerticalWork vertical{framebuffer,blurScratch,radius,inverseWindow,
                              std::min(selectedWorkers,static_cast<unsigned>(width))};
    dispatch(vertical,pixelCount,blurVertical);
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
    AmbientOcclusionWork work{framebuffer,offsets,strength,depthThreshold,
                              effectiveWorkerCount(workerCount,framebuffer.pixels.size())};
    dispatch(work,framebuffer.pixels.size(),ambientOcclusionPixels);
}



} // namespace aethergl
