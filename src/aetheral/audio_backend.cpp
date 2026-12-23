#include "audio_backend.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#elif defined(__linux__) && defined(AETHERAL_HAS_ALSA)
#include <alsa/asoundlib.h>
#endif

namespace aetheral::detail {
#ifdef _WIN32
namespace {
class WinMMBackend final:public AudioOutputBackend {
    struct Slot {WAVEHDR header{};std::vector<std::int16_t> data;bool prepared=false,submitted=false;};
    HWAVEOUT device_=nullptr;
    std::array<Slot,3> slots_;
    int channels_=0;
    std::size_t next_=0;
    std::atomic<bool> interrupted_{false};
    static constexpr std::size_t blockFrames_=512;
public:
    void open(int sampleRate,int channels)override {
        if(channels<1||channels>2)throw std::invalid_argument("WinMM output supports mono or stereo");
        channels_=channels;interrupted_=false;
        WAVEFORMATEX format{};format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=static_cast<WORD>(channels);format.nSamplesPerSec=static_cast<DWORD>(sampleRate);format.wBitsPerSample=16;format.nBlockAlign=static_cast<WORD>(channels*2);format.nAvgBytesPerSec=static_cast<DWORD>(sampleRate*channels*2);
        if(waveOutOpen(&device_,WAVE_MAPPER,&format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)throw std::runtime_error("waveOutOpen failed");
        try {for(auto& slot:slots_){slot.data.resize(blockFrames_*static_cast<std::size_t>(channels_));slot.header.lpData=reinterpret_cast<LPSTR>(slot.data.data());slot.header.dwBufferLength=static_cast<DWORD>(slot.data.size()*sizeof(std::int16_t));if(waveOutPrepareHeader(device_,&slot.header,sizeof(slot.header))!=MMSYSERR_NOERROR)throw std::runtime_error("waveOutPrepareHeader failed");slot.prepared=true;}}
        catch(...){close();throw;}
    }
    void write(const std::int16_t* input,std::size_t frames)override {
        std::size_t offset=0;
        while(offset<frames&&!interrupted_.load(std::memory_order_acquire)){Slot& slot=slots_[next_];if(slot.submitted)while((slot.header.dwFlags&WHDR_DONE)==0&&!interrupted_.load(std::memory_order_acquire))Sleep(1);if(interrupted_)return;
            const std::size_t count=std::min(blockFrames_,frames-offset),samples=count*static_cast<std::size_t>(channels_);std::copy_n(input+offset*static_cast<std::size_t>(channels_),samples,slot.data.begin());
            slot.header.dwBufferLength=static_cast<DWORD>(samples*sizeof(std::int16_t));slot.header.dwFlags&=WHDR_PREPARED;
            if(waveOutWrite(device_,&slot.header,sizeof(slot.header))!=MMSYSERR_NOERROR)throw std::runtime_error("waveOutWrite failed");
            slot.submitted=true;offset+=count;next_=(next_+1)%slots_.size();
        }
    }
    void drain()override{if(interrupted_)return;for(auto& slot:slots_)if(slot.submitted)while((slot.header.dwFlags&WHDR_DONE)==0&&!interrupted_.load(std::memory_order_acquire))Sleep(1);}
    void interrupt()noexcept override{interrupted_.store(true,std::memory_order_release);if(device_)waveOutReset(device_);}
    void close()noexcept override {
        if(device_){interrupt();for(auto& slot:slots_)if(slot.prepared){waveOutUnprepareHeader(device_,&slot.header,sizeof(slot.header));slot.prepared=false;}waveOutClose(device_);device_=nullptr;}
        channels_=0;next_=0;for(auto& slot:slots_)slot.submitted=false;
    }
    ~WinMMBackend()override{close();}
};
}
#elif defined(__linux__) && defined(AETHERAL_HAS_ALSA)
namespace {
class ALSABackend final:public AudioOutputBackend {
    snd_pcm_t* pcm_=nullptr;
    int channels_=0;
    std::atomic<bool> interrupted_{false};
public:
    void open(int sampleRate,int channels)override {
        if(channels<1||channels>2)throw std::invalid_argument("ALSA output supports mono or stereo");
        channels_=channels;interrupted_=false;
        int result=snd_pcm_open(&pcm_,"default",SND_PCM_STREAM_PLAYBACK,0);
        if(result<0)throw std::runtime_error(std::string("ALSA snd_pcm_open failed: ")+snd_strerror(result));
        result=snd_pcm_set_params(pcm_,SND_PCM_FORMAT_S16_LE,SND_PCM_ACCESS_RW_INTERLEAVED,static_cast<unsigned>(channels),static_cast<unsigned>(sampleRate),1,100000);
        if(result<0){const std::string message=std::string("ALSA format setup failed: ")+snd_strerror(result);close();throw std::runtime_error(message);}
    }
    void write(const std::int16_t* input,std::size_t frames)override {
        std::size_t offset=0;
        while(offset<frames&&!interrupted_.load(std::memory_order_acquire)){const snd_pcm_sframes_t written=snd_pcm_writei(pcm_,input+offset*static_cast<std::size_t>(channels_),frames-offset);if(written>0){offset+=static_cast<std::size_t>(written);continue;}if(interrupted_)return;
            const int result=written<0?snd_pcm_recover(pcm_,static_cast<int>(written),1):-EIO;if(result<0)throw std::runtime_error(std::string("ALSA audio write failed: ")+snd_strerror(result));}
    }
    void drain()override{if(pcm_&&!interrupted_){const int result=snd_pcm_drain(pcm_);if(result<0&&!interrupted_)throw std::runtime_error(std::string("ALSA drain failed: ")+snd_strerror(result));}}
    void interrupt()noexcept override{interrupted_.store(true,std::memory_order_release);if(pcm_)snd_pcm_drop(pcm_);}
    void close()noexcept override{if(pcm_){interrupt();snd_pcm_close(pcm_);pcm_=nullptr;}channels_=0;}
    ~ALSABackend()override{close();}
};
}
#else
namespace {
class UnavailableBackend final:public AudioOutputBackend {
public:
    void open(int,int)override {
#ifdef __linux__
        throw std::runtime_error("Linux audio output requires ALSA development files at build time");
#else
        throw std::runtime_error("native audio output is not available on this platform");
#endif
    }
    void write(const std::int16_t*,std::size_t)override{}
    void drain()override{}
    void interrupt()noexcept override{}
    void close()noexcept override{}
};
}
#endif

std::unique_ptr<AudioOutputBackend> createAudioOutputBackend() {
#ifdef _WIN32
    return std::make_unique<WinMMBackend>();
#elif defined(__linux__) && defined(AETHERAL_HAS_ALSA)
    return std::make_unique<ALSABackend>();
#else
    return std::make_unique<UnavailableBackend>();
#endif
}
}
