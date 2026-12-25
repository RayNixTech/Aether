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
enum class CommandKind:std::uint8_t {Add,Volume,Pan,Position,Pause,Resume,Stop,BusVolume,MasterVolume,Listener};
struct AudioCommand {
    CommandKind kind=CommandKind::Stop;
    std::uint64_t id=0;
    Voice::State* state=nullptr;
    std::size_t bus=0;
    float first=0,second=0;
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

std::int16_t toPcm16(float sample) {
    sample=aether::clamp(sample,-1,1);
    return static_cast<std::int16_t>(std::lround(sample*(sample<0?32768:32767)));
}
}

struct MixerControl {
    SpscCommandQueue<2048> commands;
    std::mutex producerMutex;
    std::atomic<std::size_t> activeVoices{0};
};

struct Voice::State {
    std::weak_ptr<MixerControl> control;
    AudioBuffer buffer;
    std::shared_ptr<const StreamingSound> stream;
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

void Voice::setVolume(float value){if(!state)return;value=level(value,"volume must be finite");if(auto control=state->control.lock()){std::lock_guard lock(control->producerMutex);AudioCommand command;command.kind=CommandKind::Volume;command.id=state->id;command.first=value;if(!control->commands.push(command))throw std::runtime_error("mixer command queue is full");}}
void Voice::setPan(float value){if(!state)return;if(!std::isfinite(value))throw std::invalid_argument("pan must be finite");value=aether::clamp(value,-1,1);if(auto control=state->control.lock()){std::lock_guard lock(control->producerMutex);AudioCommand command;command.kind=CommandKind::Pan;command.id=state->id;command.first=value;if(!control->commands.push(command))throw std::runtime_error("mixer command queue is full");}}
void Voice::setPosition(aether::Vec3 position,aether::Vec3 velocity){if(!state)return;if(auto control=state->control.lock()){std::lock_guard lock(control->producerMutex);AudioCommand command;command.kind=CommandKind::Position;command.id=state->id;command.position=position;command.velocity=velocity;if(!control->commands.push(command))throw std::runtime_error("mixer command queue is full");}}
void Voice::pause(){if(!state)return;if(auto control=state->control.lock()){std::lock_guard lock(control->producerMutex);AudioCommand command;command.kind=CommandKind::Pause;command.id=state->id;if(!control->commands.push(command))throw std::runtime_error("mixer command queue is full");state->paused.store(true,std::memory_order_release);}}
void Voice::resume(){if(!state)return;if(auto control=state->control.lock()){std::lock_guard lock(control->producerMutex);AudioCommand command;command.kind=CommandKind::Resume;command.id=state->id;if(!control->commands.push(command))throw std::runtime_error("mixer command queue is full");state->paused.store(false,std::memory_order_release);}}
void Voice::stop(){if(!state)return;if(auto control=state->control.lock()){std::lock_guard lock(control->producerMutex);AudioCommand command;command.kind=CommandKind::Stop;command.id=state->id;if(!control->commands.push(command))throw std::runtime_error("mixer command queue is full");state->active.store(false,std::memory_order_release);state->paused.store(false,std::memory_order_release);}else{state->active=false;state->finished=true;}}
bool Voice::playing()const{return state&&state->active.load(std::memory_order_acquire)&&!state->paused.load(std::memory_order_acquire);}

struct Mixer::Impl {
    struct Runtime {
        Voice::State* state=nullptr;
        std::uint64_t id=0;
        std::size_t bus=0;
        double cursor=0;
        float volume=1,pan=0;
        bool loop=false,paused=false,positional=false;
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
    float masterVolume=1;
    std::array<float,64> busGains{};
    std::vector<float> outputScratch=std::vector<float>(512*2);
    std::vector<std::int16_t> pcmScratch=std::vector<std::int16_t>(512*2);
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

    std::shared_ptr<Voice::State> add(const Sound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity) {
        if(!std::isfinite(pan))throw std::invalid_argument("pan must be finite");
        volume=level(volume,"volume must be finite");pan=aether::clamp(pan,-1,1);
        AudioBuffer prepared=sound.audio().sampleRate==rate?sound.audio():resample(sound.audio(),rate);
        prepared=stereoForOutput(prepared);
        auto state=std::make_shared<Voice::State>();state->control=control;state->buffer=std::move(prepared);
        std::lock_guard lock(control->producerMutex);reclaimFinishedStates();
        const auto busIt=std::find_if(buses.begin(),buses.end(),[&](const Bus& item){return item.name==bus;});if(busIt==buses.end())throw std::invalid_argument("unknown mixer bus");
        if(control->activeVoices.load(std::memory_order_relaxed)>=maxVoices)throw std::runtime_error("mixer voice capacity reached");
        state->id=nextVoiceId++;
        AudioCommand command;command.kind=CommandKind::Add;command.id=state->id;command.state=state.get();command.bus=static_cast<std::size_t>(busIt-buses.begin());command.first=volume;command.second=pan;command.flag0=loop;command.flag1=positional;command.position=position;command.velocity=velocity;
        stateOwners.push_back(state);
        control->activeVoices.fetch_add(1,std::memory_order_relaxed);
        if(!control->commands.push(command)){control->activeVoices.fetch_sub(1,std::memory_order_relaxed);stateOwners.pop_back();throw std::runtime_error("mixer command queue is full");}
        return state;
    }

    std::shared_ptr<Voice::State> add(const StreamingSound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity) {
        if(!std::isfinite(pan))throw std::invalid_argument("pan must be finite");
        volume=level(volume,"volume must be finite");pan=aether::clamp(pan,-1,1);
        if(sound.sampleRate()<=0||sound.channels()<1||sound.channels()>2||sound.frames()==0)
            throw std::invalid_argument("streaming sound needs a non-empty mono or stereo WAV");
        auto state=std::make_shared<Voice::State>();state->control=control;
        state->stream=std::make_shared<StreamingSound>(sound);
        std::lock_guard lock(control->producerMutex);reclaimFinishedStates();
        const auto busIt=std::find_if(buses.begin(),buses.end(),[&](const Bus& item){return item.name==bus;});
        if(busIt==buses.end())throw std::invalid_argument("unknown mixer bus");
        if(control->activeVoices.load(std::memory_order_relaxed)>=maxVoices)throw std::runtime_error("mixer voice capacity reached");
        state->id=nextVoiceId++;
        AudioCommand command;command.kind=CommandKind::Add;command.id=state->id;command.state=state.get();
        command.bus=static_cast<std::size_t>(busIt-buses.begin());command.first=volume;command.second=pan;
        command.flag0=loop;command.flag1=positional;command.position=position;command.velocity=velocity;
        stateOwners.push_back(state);control->activeVoices.fetch_add(1,std::memory_order_relaxed);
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
            case CommandKind::Add:
                if(voices.size()>=maxVoices){command.state->active=false;command.state->paused=false;command.state->finished=true;control->activeVoices.fetch_sub(1,std::memory_order_relaxed);break;}
                voices.push_back({command.state,command.id,command.bus,0,command.first,command.second,command.flag0,false,command.flag1,command.position,command.velocity});break;
            case CommandKind::Volume:if(auto* voice=find(command.id))voice->volume=command.first;break;
            case CommandKind::Pan:if(auto* voice=find(command.id))voice->pan=command.first;break;
            case CommandKind::Position:if(auto* voice=find(command.id)){voice->position=command.position;voice->velocity=command.velocity;voice->positional=true;}break;
            case CommandKind::Pause:if(auto* voice=find(command.id))voice->paused=true;break;
            case CommandKind::Resume:if(auto* voice=find(command.id))voice->paused=false;break;
            case CommandKind::Stop:if(auto* voice=find(command.id))finishVoice(static_cast<std::size_t>(voice-voices.data()));break;
            case CommandKind::BusVolume:if(command.bus<busGains.size())busGains[command.bus]=command.first;break;
            case CommandKind::MasterVolume:masterVolume=command.first;break;
            case CommandKind::Listener:listener=command.listener;break;
        }
    }

    void renderInto(float* output,std::size_t frames) {
        if(frames&&!output)throw std::invalid_argument("null mixer output buffer");
        processCommands();
        if(frames==0)return;
        std::fill_n(output,frames*2,0.0f);
        for(std::size_t index=0;index<voices.size();){Runtime& voice=voices[index];
            if(voice.paused){++index;continue;}
            float pan=voice.pan,attenuation=1;double step=1;
            const StreamingSound* stream=voice.state->stream.get();
            if(stream)step=static_cast<double>(stream->sampleRate())/rate;
            if(voice.positional){const auto offset=voice.position-listener.position;const float distance=aether::length(offset);const auto direction=distance>1e-8f?offset/distance:aether::Vec3{};const auto forward=aether::normalized(listener.forward);const auto up=aether::normalized(listener.up-forward*aether::dot(listener.up,forward));const auto right=aether::normalized(aether::cross(forward,up));pan=aether::clamp(aether::dot(direction,right),-1,1);attenuation=distance>=100?0:1/std::max(1.0f,distance);step*=dopplerRatio(voice.position,voice.velocity,listener,343.0f);}
            const float busGain=voice.bus<busGains.size()?busGains[voice.bus]:0;const float gain=voice.volume*attenuation*busGain;
            const float monoLeft=std::sqrt((1-pan)*0.5f)*gain,monoRight=std::sqrt((1+pan)*0.5f)*gain;
            const float stereoLeft=(pan>0?std::cos(pan*pi*0.5f):1.0f)*gain,stereoRight=(pan<0?std::cos(-pan*pi*0.5f):1.0f)*gain;
            const auto& buffer=voice.state->buffer;const int channels=stream?stream->channels():buffer.channels;
            const std::size_t count=stream?stream->frames():buffer.frames();
            if(count==0){finishVoice(index);continue;}
            bool ended=false;
            for(std::size_t frame=0;frame<frames;++frame){
                if(voice.loop){if(voice.cursor>=count)voice.cursor=std::fmod(voice.cursor,static_cast<double>(count));}
                else if(voice.cursor>=count){ended=true;break;}
                const std::size_t lo=std::min(static_cast<std::size_t>(voice.cursor),count-1),hi=voice.loop?(lo+1)%count:std::min(lo+1,count-1);const float fraction=static_cast<float>(voice.cursor-lo);
                auto readSample=[&](std::size_t at,int channel){return stream?stream->sample(at,channel):buffer.samples[at*static_cast<std::size_t>(channels)+static_cast<std::size_t>(channel)];};
                if(channels==1){const float sample=readSample(lo,0)*(1-fraction)+readSample(hi,0)*fraction;output[frame*2]+=sample*monoLeft;output[frame*2+1]+=sample*monoRight;}
                else {const float left=readSample(lo,0)*(1-fraction)+readSample(hi,0)*fraction;const float right=readSample(lo,1)*(1-fraction)+readSample(hi,1)*fraction;output[frame*2]+=left*stereoLeft;output[frame*2+1]+=right*stereoRight;}
                voice.cursor+=step;
                if(voice.positional)voice.position+=voice.velocity/static_cast<float>(rate);
            }
            if(ended){finishVoice(index);continue;}
            ++index;
        }
        for(std::size_t sample=0;sample<frames*2;++sample)output[sample]=aether::clamp(output[sample]*masterVolume,-1,1);
    }

    void outputLoop()noexcept {
        try {while(running.load(std::memory_order_acquire)){renderInto(outputScratch.data(),512);for(std::size_t i=0;i<pcmScratch.size();++i)pcmScratch[i]=toPcm16(outputScratch[i]);backend->write(pcmScratch.data(),512);}}
        catch(...){running.store(false,std::memory_order_release);}
    }

    void start() {
        std::lock_guard lifecycle(lifecycleMutex);if(running.load(std::memory_order_acquire))return;if(outputThread.joinable())outputThread.join();if(backend){backend->close();backend.reset();}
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
Voice Mixer::add(const Sound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity){return Voice(impl->add(sound,volume,pan,loop,std::move(bus),positional,position,velocity));}
Voice Mixer::add(const StreamingSound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity){return Voice(impl->add(sound,volume,pan,loop,std::move(bus),positional,position,velocity));}
Voice Mixer::play(const Sound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity){Voice voice=add(sound,volume,pan,loop,std::move(bus),positional,position,velocity);start();return voice;}
Voice Mixer::play(const StreamingSound& sound,float volume,float pan,bool loop,std::string bus,bool positional,aether::Vec3 position,aether::Vec3 velocity){Voice voice=add(sound,volume,pan,loop,std::move(bus),positional,position,velocity);start();return voice;}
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
