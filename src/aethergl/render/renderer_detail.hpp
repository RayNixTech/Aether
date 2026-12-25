#pragma once

#include "renderer.hpp"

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
