#pragma once

#include "../aether/math.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace aetheral {

struct AudioOutputDevice {
    std::string id;
    std::string name;
    bool isDefault=false;
};

struct AudioOutputOptions {
    std::string deviceName="default";
    std::uint32_t bufferFrames=512;
    std::uint32_t latencyMs=100;
};

std::vector<AudioOutputDevice> enumerateOutputDevices();

struct AudioBuffer {
    int sampleRate=44100;
    int channels=1; // Interleaved channel count; Mixer preserves mono/stereo and folds multichannel input to stereo.
    std::vector<float> samples; // interleaved, normalized to [-1, 1]
    std::size_t frames() const { return channels>0?samples.size()/static_cast<std::size_t>(channels):0; }
    float& at(std::size_t frame,int channel=0){return samples.at(frame*channels+channel);}
    float at(std::size_t frame,int channel=0)const{return samples.at(frame*channels+channel);}
    void validate() const;
};

AudioBuffer sine(float frequency,float duration,int sampleRate=44100,float amplitude=0.25f);
AudioBuffer square(float frequency,float duration,int sampleRate=44100,float amplitude=0.25f);
AudioBuffer sawtooth(float frequency,float duration,int sampleRate=44100,float amplitude=0.25f);
AudioBuffer triangle(float frequency,float duration,int sampleRate=44100,float amplitude=0.25f);
AudioBuffer noise(float duration,int sampleRate=44100,float amplitude=0.25f,std::uint32_t seed=0);
AudioBuffer silence(float duration,int sampleRate=44100,int channels=1);
AudioBuffer tone(float frequency,float duration,const std::string& waveform="sine",int sampleRate=44100,float amplitude=0.25f);
AudioBuffer mix(const std::vector<AudioBuffer>& signals);
AudioBuffer concatenate(const std::vector<AudioBuffer>& segments);
AudioBuffer gain(const AudioBuffer& input,float amount);
AudioBuffer pan(const AudioBuffer& input,float amount);
AudioBuffer trim(const AudioBuffer& input,float startSeconds,float durationSeconds);
AudioBuffer reverse(const AudioBuffer& input);
AudioBuffer fade(const AudioBuffer& input,float fadeIn=0,float fadeOut=0,bool smooth=false);
AudioBuffer normalize(const AudioBuffer& input,float peak=1);
AudioBuffer resample(const AudioBuffer& input,int targetRate);
AudioBuffer echo(const AudioBuffer& input,float delay=0.25f,float feedback=0.35f,int repeats=4,float wet=0.35f);
AudioBuffer reverb(const AudioBuffer& input,float roomSize=0.65f,float wet=0.25f,float tail=1.0f);
AudioBuffer lowPass(const AudioBuffer& input,float cutoff);
AudioBuffer highPass(const AudioBuffer& input,float cutoff);

struct AudioListener {
    aether::Vec3 position{}, forward{0,0,-1}, up{0,1,0}, velocity{};
};
AudioBuffer spatialize(const AudioBuffer& input,aether::Vec3 sourcePosition,
                       const AudioListener& listener={},float referenceDistance=1,
                       float maxDistance=100,float rolloff=1);

AudioBuffer loadWav(const std::filesystem::path& path);
void saveWav(const std::filesystem::path& path,const AudioBuffer& buffer);

class Sound {
public:
    explicit Sound(AudioBuffer data):buffer(std::move(data)){buffer.validate();}
    explicit Sound(const std::filesystem::path& path):buffer(loadWav(path)){}
    const AudioBuffer& audio() const{return buffer;}
    float duration() const{return buffer.sampleRate?static_cast<float>(buffer.frames())/buffer.sampleRate:0;}
private:
    AudioBuffer buffer;
};

// Memory-mapped WAV source. Samples are decoded on demand instead of copying the whole file.
class StreamingSound {
public:
    explicit StreamingSound(const std::filesystem::path& path);
    int sampleRate()const noexcept;
    int channels()const noexcept;
    std::size_t frames()const noexcept;
    float sample(std::size_t frame,int channel=0)const;
private:
    struct Impl;
    std::shared_ptr<Impl> impl;
};

class Playback {
public:
    Playback();
    explicit Playback(const AudioBuffer& buffer,float volume=1,AudioOutputOptions output={});
    ~Playback();
    Playback(Playback&&) noexcept;
    Playback& operator=(Playback&&) noexcept;
    Playback(const Playback&)=delete;
    Playback& operator=(const Playback&)=delete;
    bool playing() const;
    bool wait(unsigned timeoutMs=0);
    void stop();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

class Mixer;
struct MixerControl;
class Voice {
public:
    struct State;
    Voice()=default;
    void setVolume(float value);
    void setPan(float value);
    void setPosition(aether::Vec3 position,aether::Vec3 velocity={});
    void pause();
    void resume();
    void stop();
    bool playing() const;
private:
    std::shared_ptr<State> state;
    explicit Voice(std::shared_ptr<State> value):state(std::move(value)){}
    friend class Mixer;
};

class Mixer {
public:
    explicit Mixer(int sampleRate=44100,std::size_t maxVoices=256,AudioOutputOptions output={});
    ~Mixer();
    Mixer(const Mixer&)=delete;
    Mixer& operator=(const Mixer&)=delete;
    Voice add(const Sound& sound,float volume=1,float pan=0,bool loop=false,
              std::string bus="master",bool positional=false,aether::Vec3 position={},aether::Vec3 velocity={});
    Voice add(const StreamingSound& sound,float volume=1,float pan=0,bool loop=false,
              std::string bus="master",bool positional=false,aether::Vec3 position={},aether::Vec3 velocity={});
    Voice play(const Sound& sound,float volume=1,float pan=0,bool loop=false,
               std::string bus="master",bool positional=false,aether::Vec3 position={},aether::Vec3 velocity={});
    Voice play(const StreamingSound& sound,float volume=1,float pan=0,bool loop=false,
               std::string bus="master",bool positional=false,aether::Vec3 position={},aether::Vec3 velocity={});
    void createBus(const std::string& name,float volume=1);
    void setBusVolume(const std::string& name,float volume);
    void setMasterVolume(float volume);
    void setListener(AudioListener listener);
    void setOutputOptions(AudioOutputOptions options);
    const AudioOutputOptions& outputOptions()const;
    AudioBuffer render(std::size_t frames);
    // Writes stereo float samples into caller-owned memory without allocating.
    // The mixer has one render consumer; this cannot overlap start()'s output thread.
    void renderInto(float* interleavedStereo,std::size_t frames);
    void start();
    void stop();
    int sampleRate() const{return rate;}
private:
    struct Impl;
    int rate;
    std::unique_ptr<Impl> impl;
};

} // namespace aetheral
