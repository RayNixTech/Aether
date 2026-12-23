#pragma once

#include "audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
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
    return static_cast<std::size_t>(std::llround(duration*rate));
}
inline float monoAt(const AudioBuffer& buffer,std::size_t frame) {
    if(buffer.channels==1)return buffer.at(frame);
    float sum=0;
    for(int channel=0;channel<buffer.channels;++channel)sum+=buffer.at(frame,channel);
    return sum/buffer.channels;
}
} // namespace aetheral::detail
