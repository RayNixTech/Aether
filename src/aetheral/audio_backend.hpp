#pragma once

#include "audio.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace aetheral::detail {
class AudioOutputBackend {
public:
    virtual ~AudioOutputBackend()=default;
    virtual void open(int sampleRate,int channels,const AudioOutputOptions& options)=0;
    virtual void write(const std::int16_t* interleaved,std::size_t frames)=0;
    virtual void drain()=0;
    virtual void interrupt()noexcept=0;
    virtual void close()noexcept=0;
};

std::unique_ptr<AudioOutputBackend> createAudioOutputBackend();
std::vector<AudioOutputDevice> listOutputDevices();
}
