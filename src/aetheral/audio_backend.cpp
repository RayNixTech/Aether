#include "audio_backend.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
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
    std::size_t blockFrames_=512;
public:
    void open(int sampleRate,int channels,const AudioOutputOptions& options)override {
        if(channels<1||channels>2)throw std::invalid_argument("WinMM output supports mono or stereo");
        channels_=channels;interrupted_=false;blockFrames_=std::clamp<std::size_t>(options.bufferFrames,64,8192);
        UINT deviceId=WAVE_MAPPER;
        if(options.deviceName!="default"&&options.deviceName!="winmm:default") {
            std::string_view selected=options.deviceName;
            if(selected.starts_with("winmm:"))selected.remove_prefix(6);
            unsigned index=0;const auto [end,error]=std::from_chars(selected.data(),selected.data()+selected.size(),index);
            if(error!=std::errc{}||end!=selected.data()+selected.size()||index>=waveOutGetNumDevs())
                throw std::invalid_argument("invalid WinMM output device id");
            deviceId=static_cast<UINT>(index);
        }
        WAVEFORMATEX format{};format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=static_cast<WORD>(channels);format.nSamplesPerSec=static_cast<DWORD>(sampleRate);format.wBitsPerSample=16;format.nBlockAlign=static_cast<WORD>(channels*2);format.nAvgBytesPerSec=static_cast<DWORD>(sampleRate*channels*2);
        if(waveOutOpen(&device_,deviceId,&format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)throw std::runtime_error("waveOutOpen failed");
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
    void open(int sampleRate,int channels,const AudioOutputOptions& options)override {
        if(channels<1||channels>2)throw std::invalid_argument("ALSA output supports mono or stereo");
        channels_=channels;interrupted_=false;
        const char* device=options.deviceName.empty()?"default":options.deviceName.c_str();
        // snd_pcm_t is not thread-safe. Non-blocking mode lets the writer thread poll the
        // interrupt flag, so no other thread has to call into ALSA while it is running.
        int result=snd_pcm_open(&pcm_,device,SND_PCM_STREAM_PLAYBACK,SND_PCM_NONBLOCK);
        if(result<0)throw std::runtime_error(std::string("ALSA snd_pcm_open failed: ")+snd_strerror(result));
        const unsigned frameLatency=static_cast<unsigned>((static_cast<std::uint64_t>(options.bufferFrames)*1000+sampleRate-1)/sampleRate);
        const unsigned latencyMs=std::max(options.latencyMs,frameLatency);
        result=snd_pcm_set_params(pcm_,SND_PCM_FORMAT_S16_LE,SND_PCM_ACCESS_RW_INTERLEAVED,static_cast<unsigned>(channels),static_cast<unsigned>(sampleRate),1,latencyMs*1000);
        if(result<0){const std::string message=std::string("ALSA format setup failed: ")+snd_strerror(result);close();throw std::runtime_error(message);}
    }
    void write(const std::int16_t* input,std::size_t frames)override {
        std::size_t offset=0;
        while(offset<frames&&!interrupted_.load(std::memory_order_acquire)) {
            const snd_pcm_sframes_t written=snd_pcm_writei(pcm_,input+offset*static_cast<std::size_t>(channels_),frames-offset);
            if(written>0){offset+=static_cast<std::size_t>(written);continue;}
            if(written==0||written==-EAGAIN){if(snd_pcm_wait(pcm_,10)<0)std::this_thread::sleep_for(std::chrono::milliseconds(2));continue;}
            const int result=snd_pcm_recover(pcm_,static_cast<int>(written),1);
            if(result<0)throw std::runtime_error(std::string("ALSA audio write failed: ")+snd_strerror(result));
        }
    }
    void drain()override {
        while(pcm_&&!interrupted_.load(std::memory_order_acquire)) {
            const int result=snd_pcm_drain(pcm_);
            if(result==-EAGAIN){std::this_thread::sleep_for(std::chrono::milliseconds(5));continue;}
            if(result<0)throw std::runtime_error(std::string("ALSA drain failed: ")+snd_strerror(result));
            return;
        }
    }
    void interrupt()noexcept override{interrupted_.store(true,std::memory_order_release);}
    // Callers join the writer thread before close().
    void close()noexcept override{if(pcm_){interrupt();snd_pcm_drop(pcm_);snd_pcm_close(pcm_);pcm_=nullptr;}channels_=0;}
    ~ALSABackend()override{close();}
};
}
#else
namespace {
class UnavailableBackend final:public AudioOutputBackend {
public:
    void open(int,int,const AudioOutputOptions&)override {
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

std::vector<AudioOutputDevice> listOutputDevices() {
    std::vector<AudioOutputDevice> devices;
#ifdef _WIN32
    devices.push_back({"default","System default output",true});
    const UINT count=waveOutGetNumDevs();
    for(UINT index=0;index<count;++index) {
        WAVEOUTCAPSW caps{};
        if(waveOutGetDevCapsW(index,&caps,sizeof(caps))!=MMSYSERR_NOERROR)continue;
        const int length=WideCharToMultiByte(CP_UTF8,0,caps.szPname,-1,nullptr,0,nullptr,nullptr);
        std::string name(length>0?static_cast<std::size_t>(length):0,'\0');
        if(length>0){WideCharToMultiByte(CP_UTF8,0,caps.szPname,-1,name.data(),length,nullptr,nullptr);name.resize(static_cast<std::size_t>(length-1));}
        devices.push_back({"winmm:"+std::to_string(index),std::move(name),false});
    }
#elif defined(__linux__) && defined(AETHERAL_HAS_ALSA)
    void** hints=nullptr;
    if(snd_device_name_hint(-1,"pcm",&hints)<0)return devices;
    for(void** hint=hints;*hint;++hint) {
        char* io=snd_device_name_get_hint(*hint,"IOID");
        const bool playback=!io||std::string(io)=="Output";
        if(io)std::free(io);
        if(!playback)continue;
        char* id=snd_device_name_get_hint(*hint,"NAME");
        char* description=snd_device_name_get_hint(*hint,"DESC");
        if(id&&*id)devices.push_back({id,description&&*description?description:id,std::string(id)=="default"});
        std::free(id);
        std::free(description);
    }
    snd_device_name_free_hint(hints);
#endif
    return devices;
}
}
