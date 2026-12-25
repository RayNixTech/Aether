#include "audio.hpp"
#include "dsp_detail.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace aetheral {
using namespace detail;
namespace {
struct Allpass {
    std::vector<float> delay;
    std::size_t cursor=0;
    float gain=0.5f;
    float process(float input){const float delayed=delay[cursor];const float output=delayed-gain*input;delay[cursor]=input+gain*output;cursor=(cursor+1)%delay.size();return output;}
};
}
AudioBuffer mix(const std::vector<AudioBuffer>& signals){if(signals.empty())return{};const int rate=signals.front().sampleRate;int channels=1;std::size_t frames=0;std::vector<AudioBuffer> converted;converted.reserve(signals.size());
    for(const auto& signal:signals){signal.validate();if(signal.channels!=1&&channels!=1&&signal.channels!=channels)throw std::invalid_argument("mixed signals must be mono or share channel count");channels=std::max(channels,signal.channels);AudioBuffer input=signal.sampleRate==rate?signal:resample(signal,rate);frames=std::max(frames,input.frames());converted.push_back(std::move(input));}
    AudioBuffer out{rate,channels,std::vector<float>(frames*channels)};for(const auto& b:converted)for(std::size_t f=0;f<b.frames();++f)for(int c=0;c<channels;++c)out.at(f,c)+=b.at(f,b.channels==1?0:c);
    for(auto& x:out.samples)x=aether::clamp(x,-1,1);return out;}
AudioBuffer concatenate(const std::vector<AudioBuffer>& segments) {
    if(segments.empty())return{};
    const int rate=segments.front().sampleRate;
    int channels=1;
    std::size_t frames=0;
    std::vector<AudioBuffer> converted;
    converted.reserve(segments.size());
    for(const auto& segment:segments) {
        segment.validate();
        if(segment.channels!=1&&channels!=1&&segment.channels!=channels)
            throw std::invalid_argument("concatenated signals must be mono or share channel count");
        channels=std::max(channels,segment.channels);
        AudioBuffer input=segment.sampleRate==rate?segment:resample(segment,rate);
        if(input.frames()>std::numeric_limits<std::size_t>::max()-frames)
            throw std::length_error("concatenated audio is too large");
        frames+=input.frames();
        converted.push_back(std::move(input));
    }
    if(frames>std::numeric_limits<std::size_t>::max()/static_cast<std::size_t>(channels))
        throw std::length_error("concatenated audio is too large");
    AudioBuffer out{rate,channels,std::vector<float>(frames*static_cast<std::size_t>(channels))};
    std::size_t destinationFrame=0;
    for(const auto& segment:converted) {
        for(std::size_t frame=0;frame<segment.frames();++frame)
            for(int channel=0;channel<channels;++channel)
                out.at(destinationFrame+frame,channel)=segment.at(frame,segment.channels==1?0:channel);
        destinationFrame+=segment.frames();
    }
    return out;
}
AudioBuffer gain(const AudioBuffer& input,float amount) {
    input.validate();
    if(!std::isfinite(amount)||amount<0)throw std::invalid_argument("gain must be finite and non-negative");
    AudioBuffer out=input;
    for(float& sample:out.samples)sample=aether::clamp(sample*amount,-1,1);
    return out;
}
AudioBuffer pan(const AudioBuffer& input,float amount) {
    input.validate();
    if(!std::isfinite(amount)||amount< -1||amount>1)throw std::invalid_argument("pan must be in [-1, 1]");
    if(input.channels!=1&&input.channels!=2)throw std::invalid_argument("pan supports mono and stereo audio");
    AudioBuffer out{input.sampleRate,2,std::vector<float>(input.frames()*2)};
    if(input.channels==1) {
        const float left=std::sqrt((1-amount)*0.5f),right=std::sqrt((1+amount)*0.5f);
        for(std::size_t frame=0;frame<input.frames();++frame) {
            const float sample=input.at(frame);
            out.at(frame,0)=sample*left;
            out.at(frame,1)=sample*right;
        }
    } else {
        const float left=amount>0?1-amount:1;
        const float right=amount<0?1+amount:1;
        for(std::size_t frame=0;frame<input.frames();++frame) {
            out.at(frame,0)=input.at(frame,0)*left;
            out.at(frame,1)=input.at(frame,1)*right;
        }
    }
    return out;
}
AudioBuffer trim(const AudioBuffer& input,float startSeconds,float durationSeconds) {
    input.validate();
    auto boundedFrameCount=[&](float seconds,std::size_t limit) {
        validateDuration(seconds);
        const double requested=static_cast<double>(seconds)*input.sampleRate;
        if(requested>=static_cast<double>(limit))return limit;
        return std::min(limit,static_cast<std::size_t>(std::llround(requested)));
    };
    const std::size_t first=boundedFrameCount(startSeconds,input.frames());
    const std::size_t count=boundedFrameCount(durationSeconds,input.frames()-first);
    const std::size_t begin=first*static_cast<std::size_t>(input.channels);
    const std::size_t end=(first+count)*static_cast<std::size_t>(input.channels);
    return {input.sampleRate,input.channels,
            std::vector<float>(input.samples.begin()+static_cast<std::ptrdiff_t>(begin),
                               input.samples.begin()+static_cast<std::ptrdiff_t>(end))};
}
AudioBuffer reverse(const AudioBuffer& input) {
    input.validate();
    AudioBuffer out=input;
    for(std::size_t frame=0;frame<input.frames();++frame)
        for(int channel=0;channel<input.channels;++channel)
            out.at(frame,channel)=input.at(input.frames()-1-frame,channel);
    return out;
}
AudioBuffer fade(const AudioBuffer& input,float fadeIn,float fadeOut,bool smooth){input.validate();validateDuration(fadeIn);validateDuration(fadeOut);AudioBuffer out=input;const auto inFrames=std::min(out.frames(),frameCount(fadeIn,out.sampleRate)),outFrames=std::min(out.frames(),frameCount(fadeOut,out.sampleRate));
    for(std::size_t f=0;f<out.frames();++f){float gain=1;if(inFrames&&f<inFrames)gain*=inFrames==1?0:static_cast<float>(f)/(inFrames-1);if(outFrames&&f>=out.frames()-outFrames)gain*=outFrames==1?0:static_cast<float>(out.frames()-1-f)/(outFrames-1);if(smooth)gain=gain*gain*(3-2*gain);for(int c=0;c<out.channels;++c)out.at(f,c)*=gain;}return out;}
AudioBuffer normalize(const AudioBuffer& input,float peak){input.validate();peak=level(peak,"invalid peak");AudioBuffer out=input;float maximum=0;for(float x:out.samples)maximum=std::max(maximum,std::abs(x));if(maximum>1e-12f)for(auto& x:out.samples)x*=peak/maximum;return out;}
AudioBuffer resample(const AudioBuffer& input,int targetRate){input.validate();if(targetRate<=0)throw std::invalid_argument("sample rate must be positive");if(targetRate==input.sampleRate)return input;const std::size_t inputFrames=input.frames();const auto count=static_cast<std::size_t>(std::llround(static_cast<double>(inputFrames)*targetRate/input.sampleRate));AudioBuffer out{targetRate,input.channels,std::vector<float>(count*input.channels)};if(inputFrames==0||count==0)return out;
    constexpr double lobes=16.0;const double cutoff=std::min(1.0,static_cast<double>(targetRate)/input.sampleRate),radius=lobes/cutoff;std::vector<double> channelSums(static_cast<std::size_t>(input.channels));
    for(std::size_t frame=0;frame<count;++frame){const double position=static_cast<double>(frame)*input.sampleRate/targetRate;const auto first=static_cast<std::int64_t>(std::max(0.0,std::ceil(position-radius)));const auto last=static_cast<std::int64_t>(std::min(static_cast<double>(inputFrames-1),std::floor(position+radius)));double weightSum=0;std::fill(channelSums.begin(),channelSums.end(),0.0);
        for(std::int64_t source=first;source<=last;++source){const double x=(static_cast<double>(source)-position)*cutoff;if(std::abs(x)>=lobes)continue;const double window=0.42+0.5*std::cos(pi*x/lobes)+0.08*std::cos(2*pi*x/lobes);const double weight=cutoff*(std::abs(x)<1e-12?1.0:std::sin(pi*x)/(pi*x))*window;weightSum+=weight;for(int channel=0;channel<input.channels;++channel)channelSums[static_cast<std::size_t>(channel)]+=input.samples[static_cast<std::size_t>(source)*input.channels+channel]*weight;}
        if(std::abs(weightSum)>1e-12)for(int channel=0;channel<input.channels;++channel)out.samples[frame*input.channels+channel]=static_cast<float>(channelSums[static_cast<std::size_t>(channel)]/weightSum);
    }return out;}
AudioBuffer echo(const AudioBuffer& input,float delay,float feedback,int repeats,float wet){input.validate();if(delay<=0||feedback<0||feedback>=1||repeats<0)throw std::invalid_argument("invalid echo settings");wet=level(wet,"invalid wet amount");if(repeats==0||wet==0)return input;const auto df=std::max<std::size_t>(1,frameCount(delay,input.sampleRate));AudioBuffer out{input.sampleRate,input.channels,std::vector<float>((input.frames()+df*repeats)*input.channels)};
    for(std::size_t f=0;f<input.frames();++f)for(int c=0;c<input.channels;++c)out.at(f,c)=input.at(f,c);
    for(int repeat=1;repeat<=repeats;++repeat)for(std::size_t f=0;f<input.frames();++f)for(int c=0;c<input.channels;++c)out.at(f+df*repeat,c)+=input.at(f,c)*wet*std::pow(feedback,static_cast<float>(repeat));
    for(auto& x:out.samples)x=aether::clamp(x,-1,1);return out;}
AudioBuffer reverb(const AudioBuffer& input,float room,float wet,float tail){input.validate();room=level(room,"invalid room size");wet=level(wet,"invalid wet amount");validateDuration(tail);if(room==0||wet==0)return input;
    const auto tailFrames=frameCount(tail,input.sampleRate),totalFrames=input.frames()+tailFrames;AudioBuffer out{input.sampleRate,input.channels,std::vector<float>(totalFrames*input.channels)};
    const double baseDelays[]{0.0297,0.0371,0.0411,0.0437};const float feedback=0.55f+0.4f*room,damping=0.2f+0.65f*(1-room);
    for(int channel=0;channel<input.channels;++channel){std::array<std::vector<float>,4> lines;std::array<std::size_t,4> cursor{};std::array<float,4> filtered{};std::array<Allpass,2> diffusion;
        for(std::size_t line=0;line<lines.size();++line){const double seconds=baseDelays[line]+channel*0.00031;lines[line].assign(std::max<std::size_t>(1,static_cast<std::size_t>(std::lround(seconds*input.sampleRate))),0.0f);}
        diffusion[0].delay.assign(std::max<std::size_t>(1,frameCount(0.0051f+channel*0.00017f,input.sampleRate)),0.0f);diffusion[1].delay.assign(std::max<std::size_t>(1,frameCount(0.0017f+channel*0.00011f,input.sampleRate)),0.0f);
        for(std::size_t frame=0;frame<totalFrames;++frame){const float dry=frame<input.frames()?input.samples[frame*input.channels+channel]:0;float injection=dry;
            if(input.channels==2&&frame<input.frames())injection=0.88f*dry+0.12f*input.samples[frame*input.channels+(1-channel)];
            std::array<float,4> tap{};for(std::size_t line=0;line<lines.size();++line)tap[line]=lines[line][cursor[line]];
            const float a=tap[0],b=tap[1],c=tap[2],d=tap[3];const std::array<float,4> mixed{0.5f*(a+b+c+d),0.5f*(a-b+c-d),0.5f*(a+b-c-d),0.5f*(a-b-c+d)};
            const float reverberant=diffusion[1].process(diffusion[0].process(0.25f*(a+b+c+d)));
            for(std::size_t line=0;line<lines.size();++line){const float inputToLine=(line&1)?-injection:injection;const float value=feedback*mixed[line]+0.25f*inputToLine;filtered[line]+=damping*(value-filtered[line]);lines[line][cursor[line]]=filtered[line];cursor[line]=(cursor[line]+1)%lines[line].size();}
            out.samples[frame*input.channels+channel]=aether::clamp((frame<input.frames()?dry*(1-wet):0)+wet*reverberant,-1,1);
        }
    }return out;}
AudioBuffer lowPass(const AudioBuffer& input,float cutoff){input.validate();if(cutoff<=0||cutoff>=input.sampleRate*0.5f)throw std::invalid_argument("cutoff must be below Nyquist");AudioBuffer out=input;float alpha=1-std::exp(-2*pi*cutoff/input.sampleRate);for(std::size_t f=1;f<out.frames();++f)for(int c=0;c<out.channels;++c)out.at(f,c)=out.at(f-1,c)+alpha*(input.at(f,c)-out.at(f-1,c));return out;}
AudioBuffer highPass(const AudioBuffer& input,float cutoff){input.validate();if(cutoff<=0||cutoff>=input.sampleRate*0.5f)throw std::invalid_argument("cutoff must be below Nyquist");AudioBuffer out=input;float alpha=std::exp(-2*pi*cutoff/input.sampleRate);if(out.frames())for(int c=0;c<out.channels;++c)out.at(0,c)=0;for(std::size_t f=1;f<out.frames();++f)for(int c=0;c<out.channels;++c)out.at(f,c)=alpha*(out.at(f-1,c)+input.at(f,c)-input.at(f-1,c));return out;}

AudioBuffer spatialize(const AudioBuffer& input,aether::Vec3 source,const AudioListener& listener,float reference,float maximum,float rolloff){input.validate();if(reference<=0||maximum<=0||rolloff<0)throw std::invalid_argument("invalid spatial audio distances");const auto offset=source-listener.position;float distance=aether::length(offset);auto direction=distance>1e-8f?offset/distance:aether::Vec3{};auto forward=aether::normalized(listener.forward);auto up=aether::normalized(listener.up-forward*aether::dot(listener.up,forward));auto right=aether::normalized(aether::cross(forward,up));float pan=aether::clamp(aether::dot(direction,right),-1,1);
    float attenuation=distance>=maximum?0:reference/(reference+rolloff*(std::max(distance,reference)-reference));AudioBuffer out{input.sampleRate,2,std::vector<float>(input.frames()*2)};float left=std::sqrt((1-pan)*0.5f)*attenuation,rightGain=std::sqrt((1+pan)*0.5f)*attenuation;
    for(std::size_t f=0;f<input.frames();++f){float sample=monoAt(input,f);out.at(f,0)=sample*left;out.at(f,1)=sample*rightGain;}return out;}



} // namespace aetheral
