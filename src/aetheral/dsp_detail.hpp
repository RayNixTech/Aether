#pragma once

#include "audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace aetheral::detail {
inline constexpr float pi=3.14159265358979323846f;
inline float level(float value,const char* name) {
    if(!std::isfinite(value))throw std::invalid_argument(name);
    return aether::clamp(value,0,1);
}
inline void validateDuration(float value) {
    if(!std::isfinite(value)||value<0)throw std::invalid_argument("duration must be finite and non-negative");
}
inline std::size_t frameCount(float duration,int rate) {
    validateDuration(duration);
    if(rate<=0)throw std::invalid_argument("sample rate must be positive");
    const double frames=static_cast<double>(duration)*rate;
    if(frames>1e11)throw std::length_error("audio is too large");
    return static_cast<std::size_t>(std::llround(frames));
}
inline float monoAt(const AudioBuffer& buffer,std::size_t frame) {
    if(buffer.channels==1)return buffer.at(frame);
    float sum=0;
    for(int channel=0;channel<buffer.channels;++channel)sum+=buffer.at(frame,channel);
    return sum/buffer.channels;
}
// NaN becomes silence; out-of-range values are clipped.
inline std::int16_t toPcm16(float sample) {
    if(sample!=sample)return 0;
    sample=aether::clamp(sample,-1,1);
    const float scaled=sample*(sample<0?32768.0f:32767.0f);
    return static_cast<std::int16_t>(scaled+(scaled<0?-0.5f:0.5f));
}
// Keeps decaying filter tails out of the (very slow) denormal range.
inline float flushDenormal(float value) { return std::abs(value)<1e-20f?0.0f:value; }

struct SpatialBasis { aether::Vec3 position,right; };
inline SpatialBasis spatialBasis(const AudioListener& listener) {
    const auto forward=aether::normalized(listener.forward);
    const auto up=aether::normalized(listener.up-forward*aether::dot(listener.up,forward));
    return {listener.position,aether::normalized(aether::cross(forward,up))};
}
inline void spatialParameters(const SpatialBasis& basis,aether::Vec3 source,float reference,float maximum,
                              float rolloff,float& pan,float& attenuation) {
    const auto offset=source-basis.position;
    const float distance=aether::length(offset);
    const auto direction=distance>1e-8f?offset/distance:aether::Vec3{};
    pan=aether::clamp(aether::dot(direction,basis.right),-1,1);
    attenuation=distance>=maximum?0:reference/(reference+rolloff*(std::max(distance,reference)-reference));
}
} // namespace aetheral::detail
