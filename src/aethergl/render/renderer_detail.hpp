#pragma once

#include "renderer.hpp"
#include "../cpu/cpu_backend.h"

#include <type_traits>

namespace aethergl::detail {
struct PreparedVertex {
    Vec4 position{};
    Vec3 worldPosition{},normal{};
    Vec4 color{};
    Vec2 uv{};
    float fog=0;
};

inline Vec4 clampOutputColor(Vec4 c) {
    return {aether::clamp(c.x,0,1),aether::clamp(c.y,0,1),
            aether::clamp(c.z,0,1),aether::clamp(c.w,0,1)};
}
inline Vec4 loadPixel(const Framebuffer& framebuffer,std::size_t index) {
    return framebuffer.hasHDR()?framebuffer.hdrPixels[index]:framebuffer.pixels[index].toFloat();
}
inline void storePixel(Framebuffer& framebuffer,std::size_t index,Vec4 linearColor) {
    if(framebuffer.hasHDR())framebuffer.hdrPixels[index]=linearColor;
    framebuffer.pixels[index]=Color::fromFloat(clampOutputColor(linearColor));
    if(framebuffer.sampleCount>1)for(unsigned sample=0;sample<framebuffer.sampleCount;++sample) {
        const std::size_t sampleIndex=index*framebuffer.sampleCount+sample;
        if(framebuffer.hasHDR())framebuffer.multisampleHDRPixels[sampleIndex]=linearColor;
        else framebuffer.multisamplePixels[sampleIndex]=framebuffer.pixels[index];
    }
}
inline void clearFramebufferColor(Framebuffer& framebuffer,Vec4 color,CpuBackendMode mode) {
    static_assert(std::is_standard_layout_v<Color> && sizeof(Color)==4);
    static_assert(std::is_standard_layout_v<Vec4> && sizeof(Vec4)==sizeof(float)*4);
    const bool allowAvx2=mode==CpuBackendMode::Automatic&&cpuBackendSupportsAvx2();
    const std::size_t pixelCount=framebuffer.pixels.size();
    const Color output=Color::fromFloat(clampOutputColor(color));
    aether_cpu_fill_rgba8_mode(reinterpret_cast<std::uint8_t*>(framebuffer.pixels.data()),pixelCount,
                               output.r,output.g,output.b,output.a,allowAvx2);
    if(framebuffer.hasHDR()) {
        const float channels[4]={color.x,color.y,color.z,color.w};
        aether_cpu_fill_rgba32f_mode(framebuffer.hdrPixels.data(),framebuffer.hdrPixels.size(),
                                     channels,allowAvx2);
    }
    if(framebuffer.sampleCount>1) {
        if(framebuffer.hasHDR()) {
            const float channels[4]={color.x,color.y,color.z,color.w};
            aether_cpu_fill_rgba32f_mode(framebuffer.multisampleHDRPixels.data(),
                                         framebuffer.multisampleHDRPixels.size(),channels,allowAvx2);
        } else {
            aether_cpu_fill_rgba8_mode(reinterpret_cast<std::uint8_t*>(framebuffer.multisamplePixels.data()),
                                       framebuffer.multisamplePixels.size(),
                                       output.r,output.g,output.b,output.a,allowAvx2);
        }
    }
}
inline Vec4 alphaOver(Vec4 destination,Vec4 source) {
    const float alpha=aether::clamp(source.w,0,1);
    const float outAlpha=alpha+destination.w*(1-alpha);
    if(outAlpha<=1e-8f)return{};
    return {(source.x*alpha+destination.x*destination.w*(1-alpha))/outAlpha,
            (source.y*alpha+destination.y*destination.w*(1-alpha))/outAlpha,
            (source.z*alpha+destination.z*destination.w*(1-alpha))/outAlpha,
            outAlpha};
}
} // namespace aethergl::detail
