#pragma once

#include "../aether/math.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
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

// Second-order (12 dB/oct) filters. gainDb is used by Peak, LowShelf and HighShelf only.
enum class FilterType {LowPass,HighPass,BandPass,Notch,Peak,LowShelf,HighShelf};
AudioBuffer biquad(const AudioBuffer& input,FilterType type,float frequency,float q=0.7071f,float gainDb=0);
// Stereo-linked peak compressor; a high ratio (e.g. 20) makes it act as a limiter.
AudioBuffer compress(const AudioBuffer& input,float thresholdDb=-18,float ratio=4,
                     float attack=0.01f,float release=0.1f,float makeupDb=0);
// Attack/decay/release in seconds, sustain in [0, 1]. The release ends at the end of the buffer.
AudioBuffer adsr(const AudioBuffer& input,float attack,float decay,float sustain,float release);
// Equal-power crossfade of the end of `first` into the start of `second`.
AudioBuffer crossfade(const AudioBuffer& first,const AudioBuffer& second,float seconds);
// Anti-aliased (PolyBLEP) oscillators.
AudioBuffer squareBandlimited(float frequency,float duration,int sampleRate=44100,float amplitude=0.25f);
AudioBuffer sawtoothBandlimited(float frequency,float duration,int sampleRate=44100,float amplitude=0.25f);
float peakLevel(const AudioBuffer& input);
float rmsLevel(const AudioBuffer& input);

struct AudioListener {
    aether::Vec3 position{}, forward{0,0,-1}, up{0,1,0}, velocity{};
};
AudioBuffer spatialize(const AudioBuffer& input,aether::Vec3 sourcePosition,
                       const AudioListener& listener={},float referenceDistance=1,
                       float maxDistance=100,float rolloff=1);

AudioBuffer loadWav(const std::filesystem::path& path);
enum class WavFormat {Pcm16,Pcm24,Float32};
void saveWav(const std::filesystem::path& path,const AudioBuffer& buffer,WavFormat format=WavFormat::Pcm16);

// Immutable audio data. Copies share the samples, so playing a Sound does not duplicate them.
class Sound {
public:
    explicit Sound(AudioBuffer data):shared(std::make_shared<Shared>(std::move(data))){shared->buffer->validate();}
    explicit Sound(const std::filesystem::path& path):Sound(loadWav(path)){}
    Sound(const Sound&)=default;            // declaring copies keeps moves from leaving
    Sound& operator=(const Sound&)=default; // an empty Sound behind
    const AudioBuffer& audio() const{return *shared->buffer;}
    float duration() const{const auto& b=audio();return b.sampleRate?static_cast<float>(b.frames())/b.sampleRate:0;}
private:
    struct Shared {
        explicit Shared(AudioBuffer data):buffer(std::make_shared<const AudioBuffer>(std::move(data))){}
        std::shared_ptr<const AudioBuffer> buffer;
        std::mutex mutex;
        std::shared_ptr<const AudioBuffer> prepared; // cached mixer-rate mono/stereo copy
    };
    std::shared_ptr<Shared> shared;
    friend class Mixer;
};

// Memory-mapped WAV source. Samples are decoded on demand instead of copying the whole file.
class StreamingSound {
public:
    explicit StreamingSound(const std::filesystem::path& path);
    int sampleRate()const noexcept;
    int channels()const noexcept;
    std::size_t frames()const noexcept;
    float sample(std::size_t frame,int channel=0)const;
    // Decodes up to `count` interleaved frames starting at `first`; returns the number decoded.
    std::size_t read(std::size_t first,float* destination,std::size_t count)const noexcept;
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
    void setPitch(float ratio);              // playback speed, clamped to [0.125, 8]
    void setLoop(bool loop);
    void seek(float seconds);
    void fadeTo(float volume,float seconds); // click-free volume ramp
    void fadeOutAndStop(float seconds);
    float positionSeconds() const;           // updated once per rendered block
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
    void setDistanceModel(float referenceDistance,float maxDistance,float rolloff);
    void stopAll();
    std::size_t activeVoices()const noexcept;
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
