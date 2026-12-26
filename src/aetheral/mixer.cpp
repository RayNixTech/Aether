#include "audio.hpp"
#include "audio_backend.hpp"
#include "dsp_detail.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace aetheral {
using namespace detail;
namespace {
enum class CommandKind:std::uint8_t {Add,Volume,Pan,Position,Pause,Resume,Stop,BusVolume,MasterVolume,Listener,
                                     Pitch,Loop,Seek,Fade,FadeStop,Distance,StopAll};
constexpr std::size_t blockSize=512;
struct AudioCommand {
    CommandKind kind=CommandKind::Stop;
    std::uint64_t id=0;
    Voice::State* state=nullptr;
    std::size_t bus=0;
    float first=0,second=0,third=0;
    bool flag0=false,flag1=false;
    aether::Vec3 position{},velocity{};
    AudioListener listener{};
};

float dopplerRatio(aether::Vec3 source,aether::Vec3 sourceVelocity,const AudioListener& listener,float speed) {
    const auto offset=source-listener.position;const float distance=aether::length(offset);if(distance<=1e-8f)return 1;
    const auto direction=offset/distance;
    return aether::clamp((speed+aether::dot(listener.velocity,direction))/std::max(1.0f,speed+aether::dot(sourceVelocity,direction)),0.5f,2.0f);
}

void validateOutputOptions(const AudioOutputOptions& options) {
    if(options.bufferFrames<32||options.bufferFrames>65536||options.latencyMs<1||options.latencyMs>2000)
        throw std::invalid_argument("invalid audio output buffer or latency setting");
}

template<std::size_t Capacity>
class SpscCommandQueue {
    static_assert(Capacity>1);
public:
    bool push(const AudioCommand& command)noexcept {
        const auto write=write_.load(std::memory_order_relaxed);
        const auto next=(write+1)%Capacity;
        if(next==read_.load(std::memory_order_acquire))return false;
        commands_[write]=command;write_.store(next,std::memory_order_release);return true;
    }
    bool pop(AudioCommand& command)noexcept {
        const auto read=read_.load(std::memory_order_relaxed);
        if(read==write_.load(std::memory_order_acquire))return false;
        command=commands_[read];read_.store((read+1)%Capacity,std::memory_order_release);return true;
    }
private:
    std::array<AudioCommand,Capacity> commands_{};
    std::atomic<std::size_t> read_{0},write_{0};
};

AudioBuffer stereoForOutput(const AudioBuffer& source) {
    if(source.channels<=2)return source;
    AudioBuffer stereo{source.sampleRate,2,std::vector<float>(source.frames()*2)};
    constexpr float surround=0.70710678f;
    for(std::size_t frame=0;frame<source.frames();++frame){
        float left=source.at(frame,0),right=source.at(frame,1);
        if(source.channels==3){const float center=source.at(frame,2)*surround;left+=center;right+=center;}
        else if(source.channels==4){left+=source.at(frame,2)*surround;right+=source.at(frame,3)*surround;}
        else {
            const float center=source.at(frame,2)*surround;left+=center;right+=center;
            if(source.channels>=6){const float lfe=source.at(frame,3)*0.5f;left+=lfe;right+=lfe;left+=source.at(frame,4)*surround;right+=source.at(frame,5)*surround;
                for(int channel=6;channel<source.channels;++channel){const float sample=source.at(frame,channel)*0.5f;if((channel&1)==0)left+=sample;else right+=sample;}}
            else {left+=source.at(frame,3)*surround;right+=source.at(frame,4)*surround;}
        }
        stereo.at(frame,0)=left;stereo.at(frame,1)=right;
    }
    return stereo;
}


// Per-sample linear gain ramp: volume and pan changes no longer click.
struct Ramp {
    float left,right,leftStep,rightStep;
};

// Unity-speed path over contiguous samples (no interpolation).
template<int Channels>
void addDirect(float* out,const float* in,std::size_t frames,std::size_t offset,const Ramp& ramp)noexcept {
    if(ramp.leftStep==0&&ramp.rightStep==0) { // constant gain: vectorizes well
        const float left=ramp.left,right=ramp.right;
        for(std::size_t i=0;i<frames;++i) {
            out[2*i]+=in[Channels*i]*left;
            out[2*i+1]+=in[Channels*i+Channels-1]*right;
        }
        return;
    }
    for(std::size_t i=0;i<frames;++i) {
        const float n=static_cast<float>(offset+i+1);
        out[2*i]+=in[Channels*i]*(ramp.left+ramp.leftStep*n);
        out[2*i+1]+=in[Channels*i+Channels-1]*(ramp.right+ramp.rightStep*n);
    }
}

// Interpolating path for pitch, doppler and sample-rate conversion. Returns true when the source ended.
template<int Channels,class Read>
bool addInterpolated(float* out,std::size_t frames,double& cursor,double step,std::size_t count,bool loop,
                     const Ramp& ramp,Read read) {
    for(std::size_t i=0;i<frames;++i) {
        if(cursor>=count){if(!loop)return true;cursor=std::fmod(cursor,static_cast<double>(count));}
        const std::size_t lo=static_cast<std::size_t>(cursor);
        std::size_t hi=lo+1;
        if(hi>=count)hi=loop?0:count-1;
        const float fraction=static_cast<float>(cursor-lo),n=static_cast<float>(i+1);
        const float left=read(lo,0)*(1-fraction)+read(hi,0)*fraction;
        float right=left;
        if constexpr(Channels==2)right=read(lo,1)*(1-fraction)+read(hi,1)*fraction;
        out[2*i]+=left*(ramp.left+ramp.leftStep*n);
        out[2*i+1]+=right*(ramp.right+ramp.rightStep*n);
        cursor+=step;
    }
    return false;
}
}

struct MixerControl {
    SpscCommandQueue<2048> commands;
    std::mutex producerMutex;
    std::atomic<std::size_t> activeVoices{0};
};

struct Voice::State {
    std::weak_ptr<MixerControl> control;
    std::shared_ptr<const AudioBuffer> buffer;
    std::shared_ptr<const StreamingSound> stream;
    int sourceRate=0;
    std::atomic<double> position{0};
    std::uint64_t id=0;
    std::atomic<bool> active{true},paused{false},finished{false};
};

struct Playback::Impl {
    std::unique_ptr<detail::AudioOutputBackend> backend;
    std::vector<std::int16_t> pcm;
    std::atomic<bool> active{true},finished{false};
    std::thread thread;

    explicit Impl(const AudioBuffer& input,float volume,const AudioOutputOptions& output) {
        input.validate();volume=level(volume,"volume must be finite");
        const AudioBuffer data=stereoForOutput(input);
        pcm.reserve(data.samples.size());for(float sample:data.samples)pcm.push_back(toPcm16(sample*volume));
        validateOutputOptions(output);
        backend=detail::createAudioOutputBackend();backend->open(data.sampleRate,data.channels,output);
        if(data.frames()==0){active=false;finished=true;return;}
        try {thread=std::thread([this,frames=data.frames()]{try{backend->write(pcm.data(),frames);backend->drain();}catch(...){ }active=false;finished=true;});}
        catch(...){backend->close();throw;}
    }
    bool done()const noexcept{return finished.load(std::memory_order_acquire);}
    void close()noexcept{active=false;if(backend)backend->interrupt();if(thread.joinable())thread.join();if(backend)backend->close();finished=true;}
    ~Impl(){close();}
};

Playback::Playback()=default;
Playback::Playback(const AudioBuffer& data,float volume,AudioOutputOptions output):impl(std::make_unique<Impl>(data,volume,output)){}
Playback::~Playback()=default;
Playback::Playback(Playback&&)noexcept=default;
Playback& Playback::operator=(Playback&&)noexcept=default;
bool Playback::playing()const{return impl&&impl->active.load(std::memory_order_acquire)&&!impl->done();}
bool Playback::wait(unsigned timeoutMs){if(!impl)return true;const auto start=std::chrono::steady_clock::now();while(!impl->done()){if(timeoutMs&&std::chrono::steady_clock::now()-start>=std::chrono::milliseconds(timeoutMs))return false;std::this_thread::sleep_for(std::chrono::milliseconds(2));}impl->close();return true;}
void Playback::stop(){if(impl)impl->close();}

namespace {
void send(MixerControl& control,const AudioCommand& command) { // caller holds producerMutex
    if(!control.commands.push(command))throw std::runtime_error("mixer command queue is full");
}
template<class State>
bool sendToVoice(const std::shared_ptr<State>& state,CommandKind kind,float first=0,float second=0,
                 aether::Vec3 position={},aether::Vec3 velocity={}) {
    if(!state)return false;
    const auto control=state->control.lock();
    if(!control)return false;
    std::lock_guard lock(control->producerMutex);
    AudioCommand command;
    command.kind=kind;command.id=state->id;command.first=first;command.second=second;
    command.position=position;command.velocity=velocity;
    send(*control,command);
    return true;
}
float finite(float value,const char* message) {
    if(!std::isfinite(value))throw std::invalid_argument(message);
    return value;
}
}

void Voice::setVolume(float value){sendToVoice(state,CommandKind::Volume,level(value,"volume must be finite"));}
void Voice::setPan(float value){sendToVoice(state,CommandKind::Pan,aether::clamp(finite(value,"pan must be finite"),-1,1));}
void Voice::setPosition(aether::Vec3 position,aether::Vec3 velocity){sendToVoice(state,CommandKind::Position,0,0,position,velocity);}
void Voice::setPitch(float ratio){sendToVoice(state,CommandKind::Pitch,aether::clamp(finite(ratio,"pitch must be finite"),0.125f,8));}
void Voice::setLoop(bool loop){sendToVoice(state,CommandKind::Loop,loop?1.0f:0.0f);}
void Voice::seek(float seconds){validateDuration(seconds);sendToVoice(state,CommandKind::Seek,seconds);}
void Voice::fadeTo(float volume,float seconds){validateDuration(seconds);sendToVoice(state,CommandKind::Fade,level(volume,"volume must be finite"),seconds);}
void Voice::fadeOutAndStop(float seconds){validateDuration(seconds);sendToVoice(state,CommandKind::FadeStop,0,seconds);}
float Voice::positionSeconds()const{return state?static_cast<float>(state->position.load(std::memory_order_relaxed)):0;}
void Voice::pause(){if(sendToVoice(state,CommandKind::Pause))state->paused.store(true,std::memory_order_release);}
void Voice::resume(){if(sendToVoice(state,CommandKind::Resume))state->paused.store(false,std::memory_order_release);}
void Voice::stop(){
    if(!state)return;
    const bool sent=sendToVoice(state,CommandKind::Stop);
    state->active.store(false,std::memory_order_release);state->paused.store(false,std::memory_order_release);
    if(!sent)state->finished.store(true,std::memory_order_release);
}
bool Voice::playing()const{return state&&state->active.load(std::memory_order_acquire)&&!state->paused.load(std::memory_order_acquire);}

struct Mixer::Impl {
    struct Runtime {
        Voice::State* state=nullptr;
        std::uint64_t id=0;
        std::size_t bus=0;
        double cursor=0;
        float volume=1,pan=0,pitch=1;
        float fadeTarget=0,fadeStep=0;          // volume change per output frame
        std::size_t fadeLeft=0;
        float lastLeft=0,lastRight=0;           // gains at the end of the previous block
        bool loop=false,paused=false,positional=false,started=false,stopAfterFade=false;
        aether::Vec3 position{},velocity{};
    };
    struct Bus {std::string name;float gain=1;};

    int rate;
    std::size_t maxVoices;
    AudioOutputOptions outputOptions;
    std::shared_ptr<MixerControl> control=std::make_shared<MixerControl>();
    std::vector<std::shared_ptr<Voice::State>> stateOwners;
    std::vector<Runtime> voices;
    std::vector<Bus> buses{{"master",1}};
    AudioListener listener{};
    float masterVolume=1,lastMaster=1;
    float referenceDistance=1,maxDistance=100,rolloff=1;
    bool rendered=false;
    std::array<float,64> busGains{};
    std::array<float,blockSize*2> streamScratch{};
    std::vector<float> outputScratch;
    std::vector<std::int16_t> pcmScratch;
    std::unique_ptr<detail::AudioOutputBackend> backend;
    std::atomic<bool> running{false};
    std::thread outputThread;
    std::mutex lifecycleMutex;
    std::uint64_t nextVoiceId=1;

    Impl(int sampleRate,std::size_t maxVoiceCount,AudioOutputOptions options):rate(sampleRate),maxVoices(maxVoiceCount),outputOptions(std::move(options)) {
        if(rate<=0||maxVoices==0)throw std::invalid_argument("invalid mixer configuration");
        validateOutputOptions(outputOptions);
        stateOwners.reserve(maxVoices);voices.reserve(maxVoices);buses.reserve(busGains.size());busGains[0]=1;
    }
    ~Impl(){stop();for(auto& state:stateOwners){state->active=false;state->paused=false;state->finished=true;}}

    void reclaimFinishedStates(){std::erase_if(stateOwners,[](const auto& state){return state->finished.load(std::memory_order_acquire);});}

    std::shared_ptr<Voice::State> add(std::shared_ptr<Voice::State> state,float volume,float pan,bool loop,
                                      const std::string& bus,bool positional,aether::Vec3 position,aether::Vec3 velocity) {
        std::lock_guard lock(control->producerMutex);
        reclaimFinishedStates();
        const auto busIt=std::find_if(buses.begin(),buses.end(),[&](const Bus& item){return item.name==bus;});
        if(busIt==buses.end())throw std::invalid_argument("unknown mixer bus");
        if(control->activeVoices.load(std::memory_order_relaxed)>=maxVoices)throw std::runtime_error("mixer voice capacity reached");
        state->control=control;
        state->id=nextVoiceId++;
        AudioCommand command;
        command.kind=CommandKind::Add;command.id=state->id;command.state=state.get();
        command.bus=static_cast<std::size_t>(busIt-buses.begin());command.first=volume;command.second=pan;
        command.flag0=loop;command.flag1=positional;command.position=position;command.velocity=velocity;
        stateOwners.push_back(state);
        control->activeVoices.fetch_add(1,std::memory_order_relaxed);
        if(!control->commands.push(command)) {
            control->activeVoices.fetch_sub(1,std::memory_order_relaxed);stateOwners.pop_back();
            throw std::runtime_error("mixer command queue is full");
        }
        return state;
    }

    Runtime* find(std::uint64_t id){for(auto& voice:voices)if(voice.id==id)return &voice;return nullptr;}
    void finishVoice(std::size_t index) {
        Voice::State* state=voices[index].state;
        voices[index]=voices.back();voices.pop_back();
        state->active.store(false,std::memory_order_release);state->paused.store(false,std::memory_order_release);state->finished.store(true,std::memory_order_release);
        control->activeVoices.fetch_sub(1,std::memory_order_relaxed);
    }

    void processCommands() {
        AudioCommand command;
        while(control->commands.pop(command))switch(command.kind){
            case CommandKind::Add: {
                if(voices.size()>=maxVoices){command.state->active=false;command.state->paused=false;command.state->finished=true;control->activeVoices.fetch_sub(1,std::memory_order_relaxed);break;}
                Runtime voice;
                voice.state=command.state;voice.id=command.id;voice.bus=command.bus;
                voice.volume=command.first;voice.pan=command.second;voice.loop=command.flag0;voice.positional=command.flag1;
                voice.position=command.position;voice.velocity=command.velocity;
                voices.push_back(voice);break;
            }
            case CommandKind::Volume:if(auto* v=find(command.id)){v->volume=command.first;v->fadeLeft=0;v->stopAfterFade=false;}break;
            case CommandKind::Pan:if(auto* v=find(command.id))v->pan=command.first;break;
            case CommandKind::Position:if(auto* v=find(command.id)){v->position=command.position;v->velocity=command.velocity;v->positional=true;}break;
            case CommandKind::Pause:if(auto* v=find(command.id))v->paused=true;break;
            case CommandKind::Resume:if(auto* v=find(command.id))v->paused=false;break;
            case CommandKind::Stop:if(auto* v=find(command.id))finishVoice(static_cast<std::size_t>(v-voices.data()));break;
            case CommandKind::StopAll:while(!voices.empty())finishVoice(voices.size()-1);break;
            case CommandKind::Pitch:if(auto* v=find(command.id))v->pitch=command.first;break;
            case CommandKind::Loop:if(auto* v=find(command.id))v->loop=command.first!=0;break;
            case CommandKind::Seek:if(auto* v=find(command.id)){
                v->cursor=static_cast<double>(command.first)*v->state->sourceRate;
                v->state->position.store(command.first,std::memory_order_relaxed);}break;
            case CommandKind::Fade:
            case CommandKind::FadeStop:if(auto* v=find(command.id)){
                v->fadeTarget=command.first;
                v->fadeLeft=std::max<std::size_t>(1,frameCount(command.second,rate));
                v->fadeStep=(command.first-v->volume)/v->fadeLeft;
                v->stopAfterFade=command.kind==CommandKind::FadeStop;}break;
            case CommandKind::BusVolume:if(command.bus<busGains.size())busGains[command.bus]=command.first;break;
            case CommandKind::MasterVolume:masterVolume=command.first;break;
            case CommandKind::Listener:listener=command.listener;break;
            case CommandKind::Distance:referenceDistance=command.first;maxDistance=command.second;rolloff=command.third;break;
        }
    }

    // Returns true when the voice has finished.
    bool renderVoice(Runtime& voice,const SpatialBasis& basis,float* output,std::size_t frames) {
        const StreamingSound* stream=voice.state->stream.get();
        const AudioBuffer* buffer=voice.state->buffer.get();
        const int channels=stream?stream->channels():buffer->channels;
        const std::size_t count=stream?stream->frames():buffer->frames();
        if(count==0)return true;

        float pan=voice.pan,attenuation=1;
        double step=voice.pitch;
        if(stream)step*=static_cast<double>(stream->sampleRate())/rate;
        if(voice.positional) {
            spatialParameters(basis,voice.position,referenceDistance,maxDistance,rolloff,pan,attenuation);
            step*=dopplerRatio(voice.position,voice.velocity,listener,343.0f);
        }
        float panLeft,panRight;
        if(channels==1){panLeft=std::sqrt((1-pan)*0.5f);panRight=std::sqrt((1+pan)*0.5f);}
        else {panLeft=pan>0?std::cos(pan*pi*0.5f):1.0f;panRight=pan<0?std::cos(-pan*pi*0.5f):1.0f;}
        const float base=attenuation*(voice.bus<busGains.size()?busGains[voice.bus]:0);

        if(!voice.started){voice.started=true;voice.lastLeft=panLeft*voice.volume*base;voice.lastRight=panRight*voice.volume*base;}
        if(voice.fadeLeft) {
            const std::size_t n=std::min(frames,voice.fadeLeft);
            voice.fadeLeft-=n;
            voice.volume=voice.fadeLeft?voice.volume+voice.fadeStep*n:voice.fadeTarget;
        }
        const float left=panLeft*voice.volume*base,right=panRight*voice.volume*base;
        const Ramp ramp{voice.lastLeft,voice.lastRight,(left-voice.lastLeft)/frames,(right-voice.lastRight)/frames};
        voice.lastLeft=left;voice.lastRight=right;

        bool ended=false;
        if(step==1.0&&voice.cursor==std::floor(voice.cursor)) {
            std::size_t position=static_cast<std::size_t>(voice.cursor),done=0;
            while(done<frames) {
                if(position>=count){if(!voice.loop){ended=true;break;}position%=count;}
                const std::size_t n=std::min(frames-done,count-position);
                const float* source;
                if(stream){stream->read(position,streamScratch.data(),n);source=streamScratch.data();}
                else source=buffer->samples.data()+position*static_cast<std::size_t>(channels);
                if(channels==1)addDirect<1>(output+done*2,source,n,done,ramp);
                else addDirect<2>(output+done*2,source,n,done,ramp);
                done+=n;position+=n;
            }
            voice.cursor=static_cast<double>(position);
        } else {
            auto run=[&](auto read) {
                return channels==1?addInterpolated<1>(output,frames,voice.cursor,step,count,voice.loop,ramp,read)
                                  :addInterpolated<2>(output,frames,voice.cursor,step,count,voice.loop,ramp,read);
            };
            if(stream)ended=run([&](std::size_t at,int c){return stream->sample(at,c);});
            else {
                const float* data=buffer->samples.data();
                ended=run([=](std::size_t at,int c){return data[at*static_cast<std::size_t>(channels)+c];});
            }
        }
        if(voice.positional)voice.position+=voice.velocity/(static_cast<float>(rate)/frames);
        double played=voice.cursor;
        if(voice.loop&&played>=count)played=std::fmod(played,static_cast<double>(count));
        voice.state->position.store(std::min(played,static_cast<double>(count))/voice.state->sourceRate,std::memory_order_relaxed);
        return ended||(voice.stopAfterFade&&voice.fadeLeft==0);
    }

    void renderInto(float* output,std::size_t frames) {
        if(frames&&!output)throw std::invalid_argument("null mixer output buffer");
        processCommands();
        // No ramp before anything has been heard: the initial master volume applies at once.
        if(!rendered)lastMaster=masterVolume;
        if(frames==0)return;
        rendered=true;
        const SpatialBasis basis=spatialBasis(listener);
        std::fill_n(output,frames*2,0.0f);
        // Fixed-size blocks keep spatial updates regular even for huge offline renders.
        for(std::size_t offset=0;offset<frames;offset+=blockSize) {
            const std::size_t n=std::min(blockSize,frames-offset);
            float* block=output+offset*2;
            for(std::size_t index=0;index<voices.size();) {
                Runtime& voice=voices[index];
                if(!voice.paused&&renderVoice(voice,basis,block,n)){finishVoice(index);continue;}
                ++index;
            }
            const float masterStep=(masterVolume-lastMaster)/n;
            for(std::size_t f=0;f<n;++f) {
                const float g=lastMaster+masterStep*(f+1);
                block[2*f]=aether::clamp(block[2*f]*g,-1,1);
                block[2*f+1]=aether::clamp(block[2*f+1]*g,-1,1);
            }
            lastMaster=masterVolume;
        }
    }

    void outputLoop()noexcept {
        try {
            const std::size_t frames=pcmScratch.size()/2;
            while(running.load(std::memory_order_acquire)) {
                renderInto(outputScratch.data(),frames);
                for(std::size_t i=0;i<pcmScratch.size();++i)pcmScratch[i]=toPcm16(outputScratch[i]);
                backend->write(pcmScratch.data(),frames);
            }
        }
        catch(...){running.store(false,std::memory_order_release);}
    }

    void start() {
        std::lock_guard lifecycle(lifecycleMutex);if(running.load(std::memory_order_acquire))return;if(outputThread.joinable())outputThread.join();if(backend){backend->close();backend.reset();}
        const std::size_t frames=std::clamp<std::size_t>(outputOptions.bufferFrames,64,4096);
        outputScratch.assign(frames*2,0.0f);pcmScratch.assign(frames*2,0);
        backend=detail::createAudioOutputBackend();backend->open(rate,2,outputOptions);
        running.store(true,std::memory_order_release);
        try {outputThread=std::thread(&Impl::outputLoop,this);}catch(...){running=false;backend->close();backend.reset();throw;}
    }
    void stop()noexcept {
        std::lock_guard lifecycle(lifecycleMutex);running.store(false,std::memory_order_release);if(backend)backend->interrupt();if(outputThread.joinable())outputThread.join();if(backend){backend->close();backend.reset();}
    }
};

Mixer::Mixer(int sampleRate,std::size_t maxVoices,AudioOutputOptions output):rate(sampleRate),impl(std::make_unique<Impl>(sampleRate,maxVoices,std::move(output))){}
Mixer::~Mixer()=default;
Voice Mixer::add(const Sound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity) {
    pan=aether::clamp(finite(pan,"pan must be finite"),-1,1);
    volume=level(volume,"volume must be finite");
    std::shared_ptr<const AudioBuffer> data;
    {
        Sound::Shared& shared=*sound.shared;
        std::lock_guard lock(shared.mutex);
        const AudioBuffer& original=*shared.buffer;
        if(original.sampleRate==rate&&original.channels<=2)data=shared.buffer; // zero-copy
        else {
            // Convert once, then reuse for every later voice of this Sound.
            if(!shared.prepared||shared.prepared->sampleRate!=rate)
                shared.prepared=std::make_shared<const AudioBuffer>(
                    stereoForOutput(original.sampleRate==rate?original:resample(original,rate)));
            data=shared.prepared;
        }
    }
    auto state=std::make_shared<Voice::State>();
    state->buffer=std::move(data);state->sourceRate=rate;
    return Voice(impl->add(std::move(state),volume,pan,loop,bus,positional,position,velocity));
}
Voice Mixer::add(const StreamingSound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity) {
    pan=aether::clamp(finite(pan,"pan must be finite"),-1,1);
    volume=level(volume,"volume must be finite");
    if(sound.sampleRate()<=0||sound.channels()<1||sound.channels()>2||sound.frames()==0)
        throw std::invalid_argument("streaming sound needs a non-empty mono or stereo WAV");
    auto state=std::make_shared<Voice::State>();
    state->stream=std::make_shared<StreamingSound>(sound);state->sourceRate=sound.sampleRate();
    return Voice(impl->add(std::move(state),volume,pan,loop,bus,positional,position,velocity));
}
Voice Mixer::play(const Sound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity){
    Voice voice=add(sound,volume,pan,loop,std::move(bus),positional,position,velocity);
    try{start();}catch(...){voice.stop();throw;} // do not leave an orphan voice queued
    return voice;
}
Voice Mixer::play(const StreamingSound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity){
    Voice voice=add(sound,volume,pan,loop,std::move(bus),positional,position,velocity);
    try{start();}catch(...){voice.stop();throw;}
    return voice;
}
void Mixer::setDistanceModel(float reference,float maximum,float rolloff) {
    if(!(reference>0&&maximum>0&&rolloff>=0))throw std::invalid_argument("invalid spatial audio distances");
    std::lock_guard lock(impl->control->producerMutex);
    AudioCommand command;command.kind=CommandKind::Distance;command.first=reference;command.second=maximum;command.third=rolloff;
    send(*impl->control,command);
}
void Mixer::stopAll() {
    std::lock_guard lock(impl->control->producerMutex);
    AudioCommand command;command.kind=CommandKind::StopAll;
    send(*impl->control,command);
    for(auto& state:impl->stateOwners){state->active=false;state->paused=false;}
}
std::size_t Mixer::activeVoices()const noexcept{return impl->control->activeVoices.load(std::memory_order_relaxed);}
void Mixer::createBus(const std::string& name,float volume){if(name.empty()||name=="master")throw std::invalid_argument("invalid mixer bus name");volume=level(volume,"bus gain must be finite");std::lock_guard lock(impl->control->producerMutex);if(std::any_of(impl->buses.begin(),impl->buses.end(),[&](const auto& bus){return bus.name==name;}))throw std::invalid_argument("mixer bus already exists");if(impl->buses.size()>=impl->busGains.size())throw std::runtime_error("mixer bus capacity reached");const auto id=impl->buses.size();AudioCommand command;command.kind=CommandKind::BusVolume;command.bus=id;command.first=volume;if(!impl->control->commands.push(command))throw std::runtime_error("mixer command queue is full");impl->buses.push_back({name,volume});}
void Mixer::setBusVolume(const std::string& name,float volume){volume=level(volume,"bus gain must be finite");std::lock_guard lock(impl->control->producerMutex);for(std::size_t i=0;i<impl->buses.size();++i)if(impl->buses[i].name==name){AudioCommand command;command.kind=CommandKind::BusVolume;command.bus=i;command.first=volume;if(!impl->control->commands.push(command))throw std::runtime_error("mixer command queue is full");impl->buses[i].gain=volume;return;}throw std::invalid_argument("unknown mixer bus");}
void Mixer::setMasterVolume(float volume){volume=level(volume,"master gain must be finite");std::lock_guard lock(impl->control->producerMutex);AudioCommand command;command.kind=CommandKind::MasterVolume;command.first=volume;if(!impl->control->commands.push(command))throw std::runtime_error("mixer command queue is full");}
void Mixer::setListener(AudioListener listener){std::lock_guard lock(impl->control->producerMutex);AudioCommand command;command.kind=CommandKind::Listener;command.listener=listener;if(!impl->control->commands.push(command))throw std::runtime_error("mixer command queue is full");}
void Mixer::setOutputOptions(AudioOutputOptions options){validateOutputOptions(options);std::lock_guard lock(impl->lifecycleMutex);if(impl->running.load(std::memory_order_acquire))throw std::logic_error("stop mixer output before changing its device");impl->outputOptions=std::move(options);}
const AudioOutputOptions& Mixer::outputOptions()const{return impl->outputOptions;}
std::vector<AudioOutputDevice> enumerateOutputDevices(){return detail::listOutputDevices();}
AudioBuffer Mixer::render(std::size_t frames){if(impl->running.load(std::memory_order_acquire))throw std::logic_error("offline render cannot run while mixer output is active");AudioBuffer output{rate,2,std::vector<float>(frames*2)};impl->renderInto(output.samples.data(),frames);return output;}
void Mixer::renderInto(float* output,std::size_t frames){if(impl->running.load(std::memory_order_acquire))throw std::logic_error("renderInto cannot run while mixer output is active");impl->renderInto(output,frames);}
void Mixer::start(){impl->start();}
void Mixer::stop(){impl->stop();}

} // namespace aetheral
