#include <aethergl/types.hpp>
#include "renderer_detail.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace aethergl {
namespace {
bool finite(Vec2 value) { return std::isfinite(value.x)&&std::isfinite(value.y); }
bool finite(Vec3 value) { return std::isfinite(value.x)&&std::isfinite(value.y)&&std::isfinite(value.z); }
bool finite(Vec4 value) { return finite(Vec3{value.x,value.y,value.z})&&std::isfinite(value.w); }
Vec4 clampColor(Vec4 c) {
    return {aether::clamp(c.x,0,1),aether::clamp(c.y,0,1),
            aether::clamp(c.z,0,1),aether::clamp(c.w,0,1)};
}
}

Color Color::fromFloat(Vec4 v) {
    v=clampColor(v);
    return {static_cast<std::uint8_t>(std::lround(v.x*255)),
            static_cast<std::uint8_t>(std::lround(v.y*255)),
            static_cast<std::uint8_t>(std::lround(v.z*255)),
            static_cast<std::uint8_t>(std::lround(v.w*255))};
}
Vec4 Color::toFloat() const { return {r/255.0f,g/255.0f,b/255.0f,a/255.0f}; }

Framebuffer::Framebuffer(int w,int h,FramebufferMode mode,unsigned samples):sampleCount(samples),storageMode(mode) {
    if(mode!=FramebufferMode::Compact&&mode!=FramebufferMode::HDR)
        throw std::invalid_argument("invalid framebuffer mode");
    if(samples!=1&&samples!=2&&samples!=4&&samples!=8)
        throw std::invalid_argument("framebuffer sample count must be 1, 2, 4, or 8");
    resize(w,h);
}
std::size_t Framebuffer::memoryUsageBytes() const noexcept {
    std::size_t bytes=0;
    const auto add=[&](std::size_t amount) {
        if(amount>std::numeric_limits<std::size_t>::max()-bytes)bytes=std::numeric_limits<std::size_t>::max();
        else bytes+=amount;
    };
    const auto addArray=[&](std::size_t count,std::size_t elementSize) {
        add(count>std::numeric_limits<std::size_t>::max()/elementSize?
            std::numeric_limits<std::size_t>::max():count*elementSize);
    };
    addArray(hdrPixels.capacity(),sizeof(Vec4));
    addArray(pixels.capacity(),sizeof(Color));
    addArray(depth.capacity(),sizeof(float));
    addArray(multisampleHDRPixels.capacity(),sizeof(Vec4));
    addArray(multisamplePixels.capacity(),sizeof(Color));
    addArray(multisampleDepth.capacity(),sizeof(float));
    addArray(stencil.capacity(),sizeof(std::uint8_t));
    return bytes;
}
std::size_t Framebuffer::estimateMemoryUsageBytes(int w,int h,FramebufferMode mode,unsigned samples) {
    if(w<=0||h<=0)throw std::invalid_argument("framebuffer dimensions must be positive");
    if(mode!=FramebufferMode::Compact&&mode!=FramebufferMode::HDR)
        throw std::invalid_argument("invalid framebuffer mode");
    if(samples!=1&&samples!=2&&samples!=4&&samples!=8)
        throw std::invalid_argument("framebuffer sample count must be 1, 2, 4, or 8");
    const auto widthSize=static_cast<std::size_t>(w),heightSize=static_cast<std::size_t>(h);
    if(widthSize>std::numeric_limits<std::size_t>::max()/heightSize)
        throw std::length_error("framebuffer dimensions exceed addressable memory");
    const std::size_t count=widthSize*heightSize;
    const std::size_t sampleCount=static_cast<std::size_t>(samples);
    if(count>std::numeric_limits<std::size_t>::max()/sampleCount)
        throw std::length_error("multisample framebuffer dimensions exceed addressable memory");
    const std::size_t samplesTotal=count*sampleCount;
    const bool hdr=mode==FramebufferMode::HDR;
    if(count>std::vector<Color>{}.max_size()||count>std::vector<float>{}.max_size()||
       count>std::vector<std::uint8_t>{}.max_size()||
       (hdr&&count>std::vector<Vec4>{}.max_size()))
        throw std::length_error("framebuffer dimensions exceed addressable memory");
    if(samples>1&&((hdr&&samplesTotal>std::vector<Vec4>{}.max_size())||
       (!hdr&&samplesTotal>std::vector<Color>{}.max_size())||
       samplesTotal>std::vector<float>{}.max_size()))
        throw std::length_error("multisample framebuffer dimensions exceed addressable memory");

    std::size_t bytes=0;
    const auto add=[&](std::size_t items,std::size_t itemSize) {
        if(items>std::numeric_limits<std::size_t>::max()/itemSize)
            throw std::length_error("framebuffer allocation size overflows addressable memory");
        const std::size_t amount=items*itemSize;
        if(amount>std::numeric_limits<std::size_t>::max()-bytes)
            throw std::length_error("framebuffer allocation size overflows addressable memory");
        bytes+=amount;
    };
    if(hdr)add(count,sizeof(Vec4));
    add(count,sizeof(Color));
    add(count,sizeof(float));
    add(samplesTotal,sizeof(std::uint8_t));
    if(samples>1) {
        if(hdr)add(samplesTotal,sizeof(Vec4));
        else add(samplesTotal,sizeof(Color));
        add(samplesTotal,sizeof(float));
    }
    return bytes;
}
void Framebuffer::resize(int w, int h) {
    if (w<=0 || h<=0) throw std::invalid_argument("framebuffer dimensions must be positive");
    if(sampleCount!=1&&sampleCount!=2&&sampleCount!=4&&sampleCount!=8)
        throw std::invalid_argument("invalid framebuffer sample count");
    const auto widthSize=static_cast<std::size_t>(w),heightSize=static_cast<std::size_t>(h);
    const std::vector<Color> colorStorage;
    const std::vector<float> depthStorage;
    std::size_t maxPixels=std::min(colorStorage.max_size(),depthStorage.max_size());
    if(hasHDR())maxPixels=std::min(maxPixels,std::vector<Vec4>{}.max_size());
    if(widthSize>maxPixels/heightSize)
        throw std::length_error("framebuffer dimensions exceed addressable memory");
    const std::size_t count=widthSize*heightSize;
    if(count>std::vector<float>{}.max_size()/sampleCount||
       (hasHDR()&&count>std::vector<Vec4>{}.max_size()/sampleCount)||
         (!hasHDR()&&count>std::vector<Color>{}.max_size()/sampleCount)||
         count>std::vector<std::uint8_t>{}.max_size()/sampleCount)
        throw std::length_error("multisample framebuffer dimensions exceed addressable memory");
    std::vector<Vec4> nextHDR;
    if(hasHDR())nextHDR.assign(count,Vec4{0,0,0,1});
    std::vector<Color> nextPixels(count,Color{});
    std::vector<float> nextDepth(count,1.0f);
    std::vector<Vec4> nextMultisampleHDR;
    std::vector<Color> nextMultisamplePixels;
    std::vector<float> nextMultisampleDepth;
    std::vector<std::uint8_t> nextStencil;
    if(sampleCount>1) {
        const std::size_t sampleTotal=count*sampleCount;
        if(hasHDR())nextMultisampleHDR.assign(sampleTotal,Vec4{0,0,0,1});
        else nextMultisamplePixels.assign(sampleTotal,Color{});
        nextMultisampleDepth.assign(sampleTotal,1.0f);
    }
    nextStencil.assign(count*sampleCount,0);
    hdrPixels.swap(nextHDR);
    pixels.swap(nextPixels);
    depth.swap(nextDepth);
    multisampleHDRPixels.swap(nextMultisampleHDR);
    multisamplePixels.swap(nextMultisamplePixels);
    multisampleDepth.swap(nextMultisampleDepth);
    stencil.swap(nextStencil);
    width=w;height=h;
}
void Framebuffer::clear(Color c, float depthValue) {
    clearHDR(c.toFloat(),depthValue);
    clearStencil();
}
void Framebuffer::clearHDR(Vec4 color,float depthValue) {
    if(!finite(color)||color.w<0||color.w>1||!std::isfinite(depthValue)||depthValue<0||depthValue>1)
        throw std::invalid_argument("invalid framebuffer clear value");
    detail::clearFramebufferColor(*this,color,CpuBackendMode::Automatic);
    const bool allowAvx2=cpuBackendSupportsAvx2();
    aether_cpu_fill_f32_mode(depth.data(),depth.size(),depthValue,allowAvx2);
    if(sampleCount>1) {
        aether_cpu_fill_f32_mode(multisampleDepth.data(),multisampleDepth.size(),
                                 depthValue,allowAvx2);
    }
}
void Framebuffer::validate() const {
    if(width<=0||height<=0)throw std::invalid_argument("framebuffer dimensions must be positive");
    if(sampleCount!=1&&sampleCount!=2&&sampleCount!=4&&sampleCount!=8)
        throw std::invalid_argument("invalid framebuffer sample count");
    const auto widthSize=static_cast<std::size_t>(width),heightSize=static_cast<std::size_t>(height);
    if(widthSize>std::numeric_limits<std::size_t>::max()/heightSize)
        throw std::length_error("framebuffer dimensions exceed addressable memory");
    const auto count=widthSize*heightSize;
    if(count>std::numeric_limits<std::size_t>::max()/sampleCount)
        throw std::length_error("multisample framebuffer dimensions exceed addressable memory");
    if((hasHDR()?hdrPixels.size()!=count:!hdrPixels.empty())||pixels.size()!=count||depth.size()!=count)
        throw std::invalid_argument("framebuffer storage does not match dimensions");
    const auto sampleTotal=count*sampleCount;
    if((sampleCount>1&&hasHDR()&&multisampleHDRPixels.size()!=sampleTotal)||
       (sampleCount>1&&!hasHDR()&&multisamplePixels.size()!=sampleTotal)||
       (sampleCount>1&&multisampleDepth.size()!=sampleTotal)||
       (sampleCount==1&&(!multisampleHDRPixels.empty()||!multisamplePixels.empty()||!multisampleDepth.empty())))
        throw std::invalid_argument("multisample framebuffer storage does not match dimensions");
    if(stencil.size()!=sampleTotal)throw std::invalid_argument("stencil storage does not match dimensions");
    if(hasHDR())for(const Vec4 color:hdrPixels)
        if(!finite(color)||color.w<0||color.w>1)throw std::invalid_argument("framebuffer contains invalid HDR color");
    for(const float value:depth)
        if(!std::isfinite(value)||value<0||value>1)throw std::invalid_argument("framebuffer contains invalid depth");
    if(hasHDR())for(const Vec4 color:multisampleHDRPixels)
        if(!finite(color)||color.w<0||color.w>1)throw std::invalid_argument("multisample framebuffer contains invalid HDR color");
    for(const float value:multisampleDepth)
        if(!std::isfinite(value)||value<0||value>1)throw std::invalid_argument("multisample framebuffer contains invalid depth");
}
void Framebuffer::setHDRPixel(int x,int y,Vec4 color) {
    if(x<0||x>=width||y<0||y>=height)throw std::out_of_range("framebuffer pixel is outside bounds");
    if(!finite(color)||color.w<0||color.w>1)throw std::invalid_argument("invalid HDR pixel color");
    const auto index=static_cast<std::size_t>(y)*static_cast<std::size_t>(width)+static_cast<std::size_t>(x);
    if(hasHDR())hdrPixels[index]=color;
    pixels[index]=Color::fromFloat(color);
    if(sampleCount>1)for(unsigned sample=0;sample<sampleCount;++sample) {
        const std::size_t sampleIndex=index*sampleCount+sample;
        if(hasHDR())multisampleHDRPixels[sampleIndex]=color;
        else multisamplePixels[sampleIndex]=pixels[index];
    }
}
Vec4 Framebuffer::sampleColorAt(std::size_t pixelIndex,unsigned sample) const {
    if(pixelIndex>=pixels.size()||sample>=sampleCount)throw std::out_of_range("framebuffer sample is outside bounds");
    const std::size_t index=pixelIndex*sampleCount+sample;
    if(sampleCount>1)return hasHDR()?multisampleHDRPixels[index]:multisamplePixels[index].toFloat();
    return hasHDR()?hdrPixels[pixelIndex]:pixels[pixelIndex].toFloat();
}
void Framebuffer::setSampleColor(std::size_t pixelIndex,unsigned sample,Vec4 color) {
    if(pixelIndex>=pixels.size()||sample>=sampleCount)throw std::out_of_range("framebuffer sample is outside bounds");
    if(!finite(color)||color.w<0||color.w>1)throw std::invalid_argument("invalid framebuffer sample color");
    const std::size_t index=pixelIndex*sampleCount+sample;
    if(sampleCount>1) {
        if(hasHDR())multisampleHDRPixels[index]=color;
        else multisamplePixels[index]=Color::fromFloat(color);
        return;
    }
    if(hasHDR())hdrPixels[pixelIndex]=color;
    pixels[pixelIndex]=Color::fromFloat(color);
}
float Framebuffer::sampleDepthAt(std::size_t pixelIndex,unsigned sample) const {
    if(pixelIndex>=depth.size()||sample>=sampleCount)throw std::out_of_range("framebuffer sample is outside bounds");
    return sampleCount>1?multisampleDepth[pixelIndex*sampleCount+sample]:depth[pixelIndex];
}
void Framebuffer::setSampleDepth(std::size_t pixelIndex,unsigned sample,float value) {
    if(pixelIndex>=depth.size()||sample>=sampleCount)throw std::out_of_range("framebuffer sample is outside bounds");
    if(!std::isfinite(value)||value<0||value>1)throw std::invalid_argument("invalid framebuffer sample depth");
    if(sampleCount>1)multisampleDepth[pixelIndex*sampleCount+sample]=value;
    else depth[pixelIndex]=value;
}
std::uint8_t Framebuffer::stencilAt(std::size_t pixelIndex,unsigned sample) const {
    if(pixelIndex>=pixels.size()||sample>=sampleCount)throw std::out_of_range("framebuffer stencil sample is outside bounds");
    return stencil[pixelIndex*sampleCount+sample];
}
void Framebuffer::setStencil(std::size_t pixelIndex,unsigned sample,std::uint8_t value) {
    if(pixelIndex>=pixels.size()||sample>=sampleCount)throw std::out_of_range("framebuffer stencil sample is outside bounds");
    stencil[pixelIndex*sampleCount+sample]=value;
}
void Framebuffer::clearStencil(std::uint8_t value) {
    std::fill(stencil.begin(),stencil.end(),value);
}
void Framebuffer::resolveSamples() {
    if(sampleCount==1)return;
    const float reciprocal=1.0f/static_cast<float>(sampleCount);
    for(std::size_t pixelIndex=0;pixelIndex<pixels.size();++pixelIndex) {
        Vec4 color{};
        float nearestDepth=1.0f;
        for(unsigned sample=0;sample<sampleCount;++sample) {
            const std::size_t sampleIndex=pixelIndex*sampleCount+sample;
            color=color+(hasHDR()?multisampleHDRPixels[sampleIndex]:multisamplePixels[sampleIndex].toFloat());
            nearestDepth=std::min(nearestDepth,multisampleDepth[sampleIndex]);
        }
        color=color*reciprocal;
        if(hasHDR())hdrPixels[pixelIndex]=color;
        pixels[pixelIndex]=Color::fromFloat(color);
        depth[pixelIndex]=nearestDepth;
    }
}
void Framebuffer::savePPM(const std::filesystem::path& path) const {
    std::ofstream out(path,std::ios::binary);
    if (!out) throw std::runtime_error("could not create PPM file: "+path.string());
    out<<"P6\n"<<width<<' '<<height<<"\n255\n";
    for (const Color c:pixels) { out.put(static_cast<char>(c.r)); out.put(static_cast<char>(c.g)); out.put(static_cast<char>(c.b)); }
}

Texture::Texture(int w,int h,std::vector<Color> data):width(w),height(h),pixels(std::move(data)) {
    validate();
    generateMipmaps();
}
void Texture::validate() const {
    if(width<=0||height<=0||pixels.size()!=static_cast<std::size_t>(width)*height)
        throw std::invalid_argument("texture pixel count does not match dimensions");
    if((filter!=Filter::Nearest&&filter!=Filter::Bilinear&&filter!=Filter::Trilinear&&filter!=Filter::Anisotropic)||
       (addressU!=AddressMode::Repeat&&addressU!=AddressMode::Clamp&&addressU!=AddressMode::Mirror)||
       (addressV!=AddressMode::Repeat&&addressV!=AddressMode::Clamp&&addressV!=AddressMode::Mirror))
        throw std::invalid_argument("invalid texture sampler state");
    if(maxAnisotropy<1)throw std::invalid_argument("texture anisotropy must be at least one");
    int mipWidth=width,mipHeight=height;
    for(const auto& level:mipmaps) {
        if(mipWidth==1&&mipHeight==1)throw std::invalid_argument("texture has too many mip levels");
        mipWidth=std::max(1,mipWidth/2);mipHeight=std::max(1,mipHeight/2);
        if(level.size()!=static_cast<std::size_t>(mipWidth)*mipHeight)
            throw std::invalid_argument("texture mip storage does not match expected dimensions");
    }
}
void Texture::generateMipmaps() {
    validate();
    mipmaps.clear();
    int sourceWidth=width,sourceHeight=height;
    std::vector<Color> source=pixels;
    while(sourceWidth>1||sourceHeight>1) {
        const int nextWidth=std::max(1,sourceWidth/2),nextHeight=std::max(1,sourceHeight/2);
        std::vector<Color> next(static_cast<std::size_t>(nextWidth)*nextHeight);
        for(int y=0;y<nextHeight;++y)for(int x=0;x<nextWidth;++x) {
            float sum[4]{};unsigned count=0;
            const int x0=x*sourceWidth/nextWidth,x1=std::max(x0+1,(x+1)*sourceWidth/nextWidth);
            const int y0=y*sourceHeight/nextHeight,y1=std::max(y0+1,(y+1)*sourceHeight/nextHeight);
            for(int sy=y0;sy<y1;++sy)for(int sx=x0;sx<x1;++sx) {
                const Color c=source[static_cast<std::size_t>(sy)*sourceWidth+sx];
                auto linear=[&](std::uint8_t channel) {
                    const float value=channel/255.0f;
                    return colorSpace==ColorSpace::SRGB&&value>0.04045f?
                        std::pow((value+0.055f)/1.055f,2.4f):
                        (colorSpace==ColorSpace::SRGB?value/12.92f:value);
                };
                sum[0]+=linear(c.r);sum[1]+=linear(c.g);sum[2]+=linear(c.b);sum[3]+=c.a/255.0f;++count;
            }
            auto encoded=[&](float value) {
                value/=count;
                if(colorSpace==ColorSpace::SRGB)value=value<=0.0031308f?value*12.92f:1.055f*std::pow(value,1.0f/2.4f)-0.055f;
                return static_cast<std::uint8_t>(std::lround(aether::clamp(value,0,1)*255));
            };
            next[static_cast<std::size_t>(y)*nextWidth+x]={encoded(sum[0]),encoded(sum[1]),encoded(sum[2]),encoded(sum[3])};
        }
        mipmaps.push_back(next);source=std::move(next);sourceWidth=nextWidth;sourceHeight=nextHeight;
    }
}
void SamplerState::validate() const {
    if((filter!=Texture::Filter::Nearest&&filter!=Texture::Filter::Bilinear&&
        filter!=Texture::Filter::Trilinear&&filter!=Texture::Filter::Anisotropic)||
       (addressU!=Texture::AddressMode::Repeat&&addressU!=Texture::AddressMode::Clamp&&addressU!=Texture::AddressMode::Mirror)||
       (addressV!=Texture::AddressMode::Repeat&&addressV!=Texture::AddressMode::Clamp&&addressV!=Texture::AddressMode::Mirror)||
       maxAnisotropy<1||maxAnisotropy>16)
        throw std::invalid_argument("invalid sampler state");
}
Color Texture::sample(Vec2 uv,float lod,Vec2 uvDx,Vec2 uvDy) const {
    return sample(uv,lod,uvDx,uvDy,SamplerState{filter,addressU,addressV,std::clamp(maxAnisotropy,1,16)});
}
Color Texture::sample(Vec2 uv,float lod,Vec2 uvDx,Vec2 uvDy,const SamplerState& sampler) const {
    if(!finite(uv))throw std::invalid_argument("texture coordinates must be finite");
    if (width<=0 || height<=0) return {255,255,255,255};
    if(!std::isfinite(lod)||!finite(uvDx)||!finite(uvDy))throw std::invalid_argument("texture LOD and derivatives must be finite");
    auto addressed=[](int value,int size,AddressMode mode) {
        if(mode==AddressMode::Clamp)return std::clamp(value,0,size-1);
        const int period=mode==AddressMode::Repeat?size:size*2;
        int wrapped=value%period;if(wrapped<0)wrapped+=period;
        return mode==AddressMode::Repeat?wrapped:(wrapped<size?wrapped:period-1-wrapped);
    };
    auto levelSample=[&](int level,Vec2 coord,bool bilinear) {
        auto normalize=[](float value,AddressMode mode) {
            if(mode==AddressMode::Clamp)return aether::clamp(value,0,1);
            const float tile=std::floor(value),fraction=value-tile;
            if(mode==AddressMode::Repeat)return fraction;
            return std::fmod(std::abs(tile),2.0f)>=1.0f?1.0f-fraction:fraction;
        };
        coord={normalize(coord.x,sampler.addressU),normalize(coord.y,sampler.addressV)};
        int w=width,h=height;const std::vector<Color>* data=&pixels;
        for(int i=0;i<level&&i<static_cast<int>(mipmaps.size());++i){w=std::max(1,w/2);h=std::max(1,h/2);data=&mipmaps[static_cast<std::size_t>(i)];}
        auto texel=[&](int x,int y){return (*data)[static_cast<std::size_t>(addressed(y,h,sampler.addressV))*w+addressed(x,w,sampler.addressU)].toFloat();};
        if(!bilinear){const float u=coord.x*w,v=coord.y*h;return texel(static_cast<int>(std::floor(u)),static_cast<int>(std::floor(v)));}
        const float fx=coord.x*w-0.5f,fy=coord.y*h-0.5f;
        const int x=static_cast<int>(std::floor(fx)),y=static_cast<int>(std::floor(fy));
        const float tx=fx-x,ty=fy-y;
        return (texel(x,y)*(1-tx)+texel(x+1,y)*tx)*(1-ty)+
               (texel(x,y+1)*(1-tx)+texel(x+1,y+1)*tx)*ty;
    };
    auto quantize=[](Vec4 c){return Color::fromFloat(c);};
    if(sampler.filter==Filter::Nearest)return quantize(levelSample(0,uv,false));
    if(sampler.filter==Filter::Bilinear)return quantize(levelSample(0,uv,true));
    if(sampler.filter==Filter::Anisotropic) {
        const float dx=std::sqrt(uvDx.x*uvDx.x*width*width+uvDx.y*uvDx.y*height*height);
        const float dy=std::sqrt(uvDy.x*uvDy.x*width*width+uvDy.y*uvDy.y*height*height);
        if(!std::isfinite(dx)||!std::isfinite(dy))throw std::invalid_argument("texture footprint is too large");
        const Vec2 major=dx>=dy?uvDx:uvDy;
        const float majorFootprint=std::max(dx,dy),minorFootprint=std::max(1.0f,std::min(dx,dy));
        const int taps=std::clamp(static_cast<int>(std::ceil(majorFootprint/minorFootprint)),1,sampler.maxAnisotropy);
        const float anisoLod=aether::clamp(std::log2(std::max(minorFootprint,majorFootprint/taps)),
                                           0,static_cast<float>(mipmaps.size()));
        const int lower=static_cast<int>(std::floor(anisoLod));
        const int upper=std::min(static_cast<int>(mipmaps.size()),lower+1);
        const float blend=anisoLod-lower;
        Vec4 sum{};
        for(int i=0;i<taps;++i) {
            const float offset=(static_cast<float>(i)+0.5f)/taps-0.5f;
            const Vec2 tap=uv+major*offset;
            sum=sum+levelSample(lower,tap,true)*(1-blend)+levelSample(upper,tap,true)*blend;
        }
        return quantize(sum*(1.0f/taps));
    }
    const float maxLevel=static_cast<float>(mipmaps.size());
    lod=aether::clamp(lod,0,maxLevel);
    const int lower=static_cast<int>(std::floor(lod)),upper=std::min(static_cast<int>(maxLevel),lower+1);
    const float blend=lod-lower;
    return quantize(levelSample(lower,uv,true)*(1-blend)+levelSample(upper,uv,true)*blend);
}

void Material::validate() const {
    if(!finite(color)||!finite(specular)||!finite(emissive)||color.x<0||color.y<0||color.z<0||color.w<0||color.w>1||
       specular.x<0||specular.y<0||specular.z<0||emissive.x<0||emissive.y<0||emissive.z<0||
       !std::isfinite(shininess)||shininess<=0||!std::isfinite(ambient)||ambient<0||
       !std::isfinite(roughness)||roughness<0.04f||roughness>1||
       !std::isfinite(metallic)||metallic<0||metallic>1||
       !std::isfinite(alphaCutoff)||alphaCutoff<0||alphaCutoff>1)
        throw std::invalid_argument("invalid material parameters");
    if(texture)texture->validate();
    if(normalTexture)normalTexture->validate();
    if(emissionTexture)emissionTexture->validate();
}

void PointLight::validate() const {
    if(!finite(position)||!finite(color)||color.x<0||color.y<0||color.z<0||
       !std::isfinite(intensity)||intensity<0||!std::isfinite(range)||range<=0)
        throw std::invalid_argument("invalid point light parameters");
}

void SpotLight::validate() const {
    PointLight::validate();
    if(!finite(direction)||aether::length(direction)<=1e-8f||
       !std::isfinite(innerAngle)||!std::isfinite(outerAngle)||
       innerAngle<0||outerAngle<=innerAngle||outerAngle>180)
        throw std::invalid_argument("spotlight angles must satisfy 0 <= inner < outer <= 180");
}

ShadowMap::ShadowMap(int w,int h){resize(w,h);}
void ShadowMap::resize(int w,int h) {
    if(w<=0||h<=0)throw std::invalid_argument("shadow map dimensions must be positive");
    width=w;height=h;depth.assign(static_cast<std::size_t>(w)*h,1.0f);
}
void ShadowMap::clear(float value) {
    if(!std::isfinite(value)||value<0||value>1)throw std::invalid_argument("shadow depth must be in [0,1]");
    std::fill(depth.begin(),depth.end(),value);
}
void ShadowMap::validate() const {
    if(width<=0||height<=0||depth.size()!=static_cast<std::size_t>(width)*height)
        throw std::invalid_argument("shadow map storage does not match dimensions");
    if(!std::all_of(lightViewProjection.values.begin(),lightViewProjection.values.end(),[](float v){return std::isfinite(v);}))
        throw std::invalid_argument("shadow matrix must be finite");
}
void DirectionalLight::validate() const {
    if(!finite(direction)||aether::length(direction)<=1e-8f||!finite(color)||
       color.x<0||color.y<0||color.z<0||!std::isfinite(intensity)||intensity<0||
       !std::isfinite(shadowBias)||shadowBias<0)
        throw std::invalid_argument("invalid directional light parameters");
    if(shadowMap)shadowMap->validate();
}

void Fog::validate() const {
    if(!finite(color)||color.x<0||color.y<0||color.z<0||
       !std::isfinite(start)||!std::isfinite(end)||start<0||end<=start)
        throw std::invalid_argument("fog requires finite color and 0 <= start < end");
}

void Mesh::validate() const {
    if((!normals.empty()&&normals.size()!=positions.size())||
       (!uvs.empty()&&uvs.size()!=positions.size())||
       (!colors.empty()&&colors.size()!=positions.size())||
       (!materialIds.empty()&&materialIds.size()!=triangles.size()))
        throw std::invalid_argument("mesh vertex attributes must match positions and triangle count");
    for(const Vec3 position:positions)
        if(!finite(position))throw std::invalid_argument("mesh contains a non-finite position");
    for(const Vec3 normal:normals)
        if(!finite(normal))throw std::invalid_argument("mesh contains a non-finite normal");
    for(const Vec2 uv:uvs)
        if(!finite(uv))throw std::invalid_argument("mesh contains a non-finite texture coordinate");
    for(const Vec4 color:colors)
        if(!finite(color)||color.w<0||color.w>1)throw std::invalid_argument("mesh contains an invalid vertex color");
    for(const auto& triangle:triangles)
        for(const auto index:triangle)
            if(index>=positions.size())throw std::invalid_argument("mesh triangle index is outside the vertex array");
    for(const auto& [name,material]:materials) {
        (void)name;
        material.validate();
    }
}

void Mesh::generateNormals() {
    for(const auto& triangle:triangles)
        for(const auto index:triangle)
            if(index>=positions.size())throw std::invalid_argument("mesh triangle index is outside the vertex array");
    normals.assign(positions.size(),{});
    for (auto tri:triangles) {
        const Vec3 n=aether::normalized(aether::cross(positions[tri[1]]-positions[tri[0]],positions[tri[2]]-positions[tri[0]]));
        normals[tri[0]]+=n; normals[tri[1]]+=n; normals[tri[2]]+=n;
    }
    for (auto& n:normals) n=aether::normalized(n);
}
Mesh Mesh::cube(float size) {
    if(!std::isfinite(size)||size<=0)throw std::invalid_argument("cube size must be finite and positive");
    const float h=size*0.5f;
    const std::array<std::array<Vec3,4>,6> faces = {{
        std::array<Vec3,4>{{{-h,-h,h},{h,-h,h},{h,h,h},{-h,h,h}}},
        std::array<Vec3,4>{{{h,-h,-h},{-h,-h,-h},{-h,h,-h},{h,h,-h}}},
        std::array<Vec3,4>{{{h,-h,h},{h,-h,-h},{h,h,-h},{h,h,h}}},
        std::array<Vec3,4>{{{-h,-h,-h},{-h,-h,h},{-h,h,h},{-h,h,-h}}},
        std::array<Vec3,4>{{{-h,h,h},{h,h,h},{h,h,-h},{-h,h,-h}}},
        std::array<Vec3,4>{{{-h,-h,-h},{h,-h,-h},{h,-h,h},{-h,-h,h}}}
    }};
    const std::array<Vec4,6> colors{{{1,.3f,.25f,1},{.3f,.7f,1,1},{.4f,1,.45f,1},{1,.75f,.3f,1},{.8f,.4f,1,1},{.3f,1,.9f,1}}};
    Mesh m;
    for (std::size_t f=0;f<faces.size();++f) {
        const auto base=static_cast<std::uint32_t>(m.positions.size());
        const Vec3 normal=aether::normalized(aether::cross(faces[f][1]-faces[f][0],faces[f][2]-faces[f][0]));
        for (int i=0;i<4;++i) {
            m.positions.push_back(faces[f][i]); m.normals.push_back(normal); m.colors.push_back(colors[f]);
        }
        m.uvs.insert(m.uvs.end(),{{0,1},{1,1},{1,0},{0,0}});
        m.triangles.push_back({base,base+1,base+2}); m.triangles.push_back({base,base+2,base+3});
    }
    return m;
}

Mat4 Camera::view() const { return aether::lookAt(position,target,up); }
Mat4 Camera::projection() const { return aether::perspective(fovY,aspect,nearPlane,farPlane); }
void Camera::resize(int w,int h) { if(w<=0||h<=0) throw std::invalid_argument("camera viewport must be positive"); aspect=static_cast<float>(w)/h; }
void Camera::lookAt(Vec3 t,Vec3 u) { aether::lookAt(position,t,u); target=t; up=u; }


} // namespace aethergl
