#include "audio.hpp"
#include "dsp_detail.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace aetheral {
using namespace detail;
namespace {
struct Allpass {
    std::vector<float> delay;
    std::size_t cursor=0;
    float gain=0.5f;
    float process(float input) {
        const float delayed=delay[cursor],output=delayed-gain*input;
        delay[cursor]=detail::flushDenormal(input+gain*output);
        if(++cursor==delay.size())cursor=0;
        return output;
    }
};
}
AudioBuffer mix(const std::vector<AudioBuffer>& signals) {
    if(signals.empty())return{};
    const int rate=signals.front().sampleRate;
    int channels=1;
    std::size_t frames=0;
    std::vector<AudioBuffer> resampled;            // only signals that need conversion are copied
    resampled.reserve(signals.size());
    std::vector<const AudioBuffer*> inputs;
    for(const auto& signal:signals) {
        signal.validate();
        if(signal.channels!=1&&channels!=1&&signal.channels!=channels)
            throw std::invalid_argument("mixed signals must be mono or share channel count");
        channels=std::max(channels,signal.channels);
        const AudioBuffer* input=&signal;
        if(signal.sampleRate!=rate){resampled.push_back(resample(signal,rate));input=&resampled.back();}
        frames=std::max(frames,input->frames());
        inputs.push_back(input);
    }
    AudioBuffer out{rate,channels,std::vector<float>(frames*channels)};
    for(const AudioBuffer* b:inputs) {
        if(b->channels==channels)
            for(std::size_t i=0;i<b->samples.size();++i)out.samples[i]+=b->samples[i];
        else
            for(std::size_t f=0;f<b->frames();++f)
                for(int c=0;c<channels;++c)out.samples[f*channels+c]+=b->samples[f];
    }
    for(auto& x:out.samples)x=aether::clamp(x,-1,1);
    return out;
}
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
AudioBuffer fade(const AudioBuffer& input,float fadeIn,float fadeOut,bool smooth) {
    input.validate();
    validateDuration(fadeIn);validateDuration(fadeOut);
    AudioBuffer out=input;
    const std::size_t total=out.frames(),channels=out.channels;
    const auto inFrames=std::min(total,frameCount(fadeIn,out.sampleRate));
    const auto outFrames=std::min(total,frameCount(fadeOut,out.sampleRate));
    auto apply=[&](std::size_t f) {
        float g=1;
        if(inFrames&&f<inFrames)g*=inFrames==1?0:static_cast<float>(f)/(inFrames-1);
        if(outFrames&&f>=total-outFrames)g*=outFrames==1?0:static_cast<float>(total-1-f)/(outFrames-1);
        if(smooth)g=g*g*(3-2*g);
        for(std::size_t c=0;c<channels;++c)out.samples[f*channels+c]*=g;
    };
    // Only the faded regions are touched; the middle of the signal has unit gain.
    for(std::size_t f=0;f<inFrames;++f)apply(f);
    for(std::size_t f=std::max(inFrames,total-outFrames);f<total;++f)apply(f);
    return out;
}

AudioBuffer normalize(const AudioBuffer& input,float peak) {
    input.validate();
    peak=level(peak,"invalid peak");
    AudioBuffer out=input;
    const float maximum=peakLevel(input);
    if(maximum>1e-12f){const float scale=peak/maximum;for(auto& x:out.samples)x*=scale;}
    return out;
}

namespace {
constexpr double sincLobes=16.0;
double sincWeight(double x,double cutoff) {
    x*=cutoff;
    if(std::abs(x)>=sincLobes)return 0;
    constexpr double pid=3.14159265358979323846;
    const double window=0.42+0.5*std::cos(pid*x/sincLobes)+0.08*std::cos(2*pid*x/sincLobes);
    return cutoff*(std::abs(x)<1e-12?1.0:std::sin(pid*x)/(pid*x))*window;
}
}

// Windowed-sinc resampler. For rational rate ratios (44.1k<->48k and the like) the filter
// weights repeat, so they are computed once per phase instead of once per output tap.
AudioBuffer resample(const AudioBuffer& input,int targetRate) {
    input.validate();
    if(targetRate<=0)throw std::invalid_argument("sample rate must be positive");
    if(targetRate==input.sampleRate)return input;
    const auto inputFrames=static_cast<std::int64_t>(input.frames());
    const auto count=static_cast<std::size_t>(std::llround(static_cast<double>(inputFrames)*targetRate/input.sampleRate));
    const std::size_t channels=input.channels;
    AudioBuffer out{targetRate,input.channels,std::vector<float>(count*channels)};
    if(inputFrames==0||count==0)return out;

    const int divisor=std::gcd(targetRate,input.sampleRate);
    const std::int64_t up=targetRate/divisor,down=input.sampleRate/divisor;
    const double cutoff=std::min(1.0,static_cast<double>(targetRate)/input.sampleRate);
    const auto half=static_cast<std::int64_t>(std::ceil(sincLobes/cutoff));
    const std::int64_t taps=2*half+1;
    const bool cached=up<=(std::int64_t{1}<<20)/taps;
    std::vector<double> table(cached?static_cast<std::size_t>(up*taps):0),scratch(cached?0:static_cast<std::size_t>(taps));
    std::vector<char> ready(cached?static_cast<std::size_t>(up):0,0);
    std::vector<double> sums(channels);

    for(std::size_t frame=0;frame<count;++frame) {
        const std::int64_t numerator=static_cast<std::int64_t>(frame)*down;
        const std::int64_t base=numerator/up,phase=numerator%up;
        double* weights=cached?table.data()+phase*taps:scratch.data();
        if(!cached||!ready[static_cast<std::size_t>(phase)]) {
            const double fraction=static_cast<double>(phase)/up;
            for(std::int64_t k=0;k<taps;++k)weights[k]=sincWeight(static_cast<double>(k-half)-fraction,cutoff);
            if(cached)ready[static_cast<std::size_t>(phase)]=1;
        }
        const std::int64_t first=std::max<std::int64_t>(0,base-half),last=std::min(inputFrames-1,base+half);
        const double* w=weights+(first-(base-half));
        const float* source=input.samples.data()+static_cast<std::size_t>(first)*channels;
        const std::int64_t n=last-first+1;
        double weightSum=0;
        std::fill(sums.begin(),sums.end(),0.0);
        if(channels==1) {
            double a=0;
            for(std::int64_t i=0;i<n;++i){weightSum+=w[i];a+=source[i]*w[i];}
            sums[0]=a;
        } else if(channels==2) {
            double a=0,b=0;
            for(std::int64_t i=0;i<n;++i){weightSum+=w[i];a+=source[2*i]*w[i];b+=source[2*i+1]*w[i];}
            sums[0]=a;sums[1]=b;
        } else {
            for(std::int64_t i=0;i<n;++i){weightSum+=w[i];for(std::size_t c=0;c<channels;++c)sums[c]+=source[i*channels+c]*w[i];}
        }
        if(std::abs(weightSum)>1e-12)
            for(std::size_t c=0;c<channels;++c)out.samples[frame*channels+c]=static_cast<float>(sums[c]/weightSum);
    }
    return out;
}

AudioBuffer echo(const AudioBuffer& input,float delay,float feedback,int repeats,float wet) {
    input.validate();
    if(!std::isfinite(delay)||delay<=0||!(feedback>=0&&feedback<1)||repeats<0)
        throw std::invalid_argument("invalid echo settings");
    wet=level(wet,"invalid wet amount");
    if(repeats==0||wet==0)return input;
    const auto delayFrames=std::max<std::size_t>(1,frameCount(delay,input.sampleRate));
    const std::size_t channels=input.channels,length=input.samples.size();
    if(delayFrames>(std::size_t{1}<<31)/static_cast<std::size_t>(repeats))throw std::length_error("echo tail is too large");
    AudioBuffer out{input.sampleRate,input.channels,std::vector<float>((input.frames()+delayFrames*repeats)*channels)};
    std::copy(input.samples.begin(),input.samples.end(),out.samples.begin());
    for(int repeat=1;repeat<=repeats;++repeat) {
        const float g=wet*std::pow(feedback,static_cast<float>(repeat));
        if(g<1e-6f)break; // below -120 dB
        float* target=out.samples.data()+delayFrames*repeat*channels;
        for(std::size_t i=0;i<length;++i)target[i]+=input.samples[i]*g;
    }
    for(auto& x:out.samples)x=aether::clamp(x,-1,1);
    return out;
}

AudioBuffer reverb(const AudioBuffer& input,float room,float wet,float tail) {
    input.validate();
    room=level(room,"invalid room size");wet=level(wet,"invalid wet amount");validateDuration(tail);
    if(room==0||wet==0)return input;
    const std::size_t channels=input.channels,inputFrames=input.frames();
    const std::size_t totalFrames=inputFrames+frameCount(tail,input.sampleRate);
    AudioBuffer out{input.sampleRate,input.channels,std::vector<float>(totalFrames*channels)};
    const double baseDelays[]{0.0297,0.0371,0.0411,0.0437};
    const float feedback=0.55f+0.4f*room,damping=0.2f+0.65f*(1-room);
    for(std::size_t channel=0;channel<channels;++channel) {
        std::array<std::vector<float>,4> lines;
        std::array<std::size_t,4> cursor{};
        std::array<float,4> filtered{};
        std::array<Allpass,2> diffusion;
        for(std::size_t line=0;line<4;++line)
            lines[line].assign(std::max<std::size_t>(1,static_cast<std::size_t>(std::lround((baseDelays[line]+channel*0.00031)*input.sampleRate))),0.0f);
        diffusion[0].delay.assign(std::max<std::size_t>(1,frameCount(0.0051f+channel*0.00017f,input.sampleRate)),0.0f);
        diffusion[1].delay.assign(std::max<std::size_t>(1,frameCount(0.0017f+channel*0.00011f,input.sampleRate)),0.0f);
        for(std::size_t frame=0;frame<totalFrames;++frame) {
            const float dry=frame<inputFrames?input.samples[frame*channels+channel]:0;
            float injection=dry;
            if(channels==2&&frame<inputFrames)injection=0.88f*dry+0.12f*input.samples[frame*2+(1-channel)];
            const float a=lines[0][cursor[0]],b=lines[1][cursor[1]],c=lines[2][cursor[2]],d=lines[3][cursor[3]];
            const std::array<float,4> mixed{0.5f*(a+b+c+d),0.5f*(a-b+c-d),0.5f*(a+b-c-d),0.5f*(a-b-c+d)};
            const float reverberant=diffusion[1].process(diffusion[0].process(0.25f*(a+b+c+d)));
            for(std::size_t line=0;line<4;++line) {
                const float value=feedback*mixed[line]+0.25f*((line&1)?-injection:injection);
                filtered[line]=flushDenormal(filtered[line]+damping*(value-filtered[line]));
                lines[line][cursor[line]]=filtered[line];
                if(++cursor[line]==lines[line].size())cursor[line]=0;
            }
            out.samples[frame*channels+channel]=aether::clamp(dry*(1-wet)+wet*reverberant,-1,1);
        }
    }
    return out;
}

namespace {
// One-pole filters are limited by the dependency on the previous sample, so both stereo
// channels are advanced in the same loop to let the CPU overlap them.
template<std::size_t Channels>
void lowPassRun(const float* in,float* out,std::size_t frames,std::size_t stride,float alpha) {
    float state[Channels];
    for(std::size_t c=0;c<Channels;++c)out[c]=state[c]=in[c];
    for(std::size_t f=1;f<frames;++f)
        for(std::size_t c=0;c<Channels;++c) {
            state[c]=flushDenormal(state[c]+alpha*(in[f*stride+c]-state[c]));
            out[f*stride+c]=state[c];
        }
}
template<std::size_t Channels>
void highPassRun(const float* in,float* out,std::size_t frames,std::size_t stride,float alpha) {
    float state[Channels]{};
    for(std::size_t c=0;c<Channels;++c)out[c]=0;
    for(std::size_t f=1;f<frames;++f)
        for(std::size_t c=0;c<Channels;++c) {
            const std::size_t i=f*stride+c;
            state[c]=flushDenormal(alpha*(state[c]+in[i]-in[i-stride]));
            out[i]=state[c];
        }
}
}

AudioBuffer lowPass(const AudioBuffer& input,float cutoff) {
    input.validate();
    if(!(cutoff>0&&cutoff<input.sampleRate*0.5f))throw std::invalid_argument("cutoff must be below Nyquist");
    AudioBuffer out=input;
    const float alpha=1-std::exp(-2*pi*cutoff/input.sampleRate);
    const std::size_t channels=input.channels,frames=input.frames();
    if(frames==0)return out;
    if(channels==2)lowPassRun<2>(input.samples.data(),out.samples.data(),frames,2,alpha);
    else for(std::size_t c=0;c<channels;++c)lowPassRun<1>(input.samples.data()+c,out.samples.data()+c,frames,channels,alpha);
    return out;
}

AudioBuffer highPass(const AudioBuffer& input,float cutoff) {
    input.validate();
    if(!(cutoff>0&&cutoff<input.sampleRate*0.5f))throw std::invalid_argument("cutoff must be below Nyquist");
    AudioBuffer out=input;
    const float alpha=std::exp(-2*pi*cutoff/input.sampleRate);
    const std::size_t channels=input.channels,frames=input.frames();
    if(frames==0)return out;
    if(channels==2)highPassRun<2>(input.samples.data(),out.samples.data(),frames,2,alpha);
    else for(std::size_t c=0;c<channels;++c)highPassRun<1>(input.samples.data()+c,out.samples.data()+c,frames,channels,alpha);
    return out;
}

AudioBuffer biquad(const AudioBuffer& input,FilterType type,float frequency,float q,float gainDb) {
    input.validate();
    if(!(frequency>0&&frequency<input.sampleRate*0.5f))throw std::invalid_argument("frequency must be below Nyquist");
    if(!(q>0)||!std::isfinite(q)||!std::isfinite(gainDb))throw std::invalid_argument("invalid filter settings");
    const double w=2*3.14159265358979323846*frequency/input.sampleRate,cs=std::cos(w),alpha=std::sin(w)/(2*q);
    const double A=std::pow(10.0,gainDb/40.0),beta=2*std::sqrt(A)*alpha;
    double b0=1,b1=0,b2=0,a0=1+alpha,a1=-2*cs,a2=1-alpha; // RBJ Audio EQ Cookbook
    switch(type) {
        case FilterType::LowPass:  b0=(1-cs)/2;b1=1-cs;b2=b0;break;
        case FilterType::HighPass: b0=(1+cs)/2;b1=-(1+cs);b2=b0;break;
        case FilterType::BandPass: b0=alpha;b1=0;b2=-alpha;break;
        case FilterType::Notch:    b0=1;b1=-2*cs;b2=1;break;
        case FilterType::Peak:     b0=1+alpha*A;b1=-2*cs;b2=1-alpha*A;a0=1+alpha/A;a2=1-alpha/A;break;
        case FilterType::LowShelf:
            b0=A*((A+1)-(A-1)*cs+beta);b1=2*A*((A-1)-(A+1)*cs);b2=A*((A+1)-(A-1)*cs-beta);
            a0=(A+1)+(A-1)*cs+beta;a1=-2*((A-1)+(A+1)*cs);a2=(A+1)+(A-1)*cs-beta;break;
        case FilterType::HighShelf:
            b0=A*((A+1)+(A-1)*cs+beta);b1=-2*A*((A-1)+(A+1)*cs);b2=A*((A+1)+(A-1)*cs-beta);
            a0=(A+1)-(A-1)*cs+beta;a1=2*((A-1)-(A+1)*cs);a2=(A+1)-(A-1)*cs-beta;break;
        default: throw std::invalid_argument("unknown filter type");
    }
    b0/=a0;b1/=a0;b2/=a0;a1/=a0;a2/=a0;
    AudioBuffer out=input;
    const std::size_t channels=input.channels;
    for(std::size_t c=0;c<channels;++c) {
        double z1=0,z2=0;
        for(std::size_t i=c;i<out.samples.size();i+=channels) {
            const double x=input.samples[i],y=b0*x+z1;
            z1=b1*x-a1*y+z2;z2=b2*x-a2*y;
            if(std::abs(z1)<1e-30)z1=0;
            if(std::abs(z2)<1e-30)z2=0;
            out.samples[i]=static_cast<float>(y);
        }
    }
    return out;
}

AudioBuffer compress(const AudioBuffer& input,float thresholdDb,float ratio,float attack,float release,float makeupDb) {
    input.validate();
    validateDuration(attack);validateDuration(release);
    if(!std::isfinite(thresholdDb)||!std::isfinite(makeupDb)||!(ratio>=1))throw std::invalid_argument("invalid compressor settings");
    auto coefficient=[&](float seconds){return seconds>0?std::exp(-1.0f/(seconds*input.sampleRate)):0.0f;};
    const float up=coefficient(attack),down=coefficient(release),slope=1-1/ratio;
    AudioBuffer out=input;
    const std::size_t channels=input.channels;
    float envelope=0;
    for(std::size_t f=0;f<input.frames();++f) {
        float peak=0;
        for(std::size_t c=0;c<channels;++c)peak=std::max(peak,std::abs(input.samples[f*channels+c]));
        const float k=peak>envelope?up:down;
        envelope=flushDenormal(peak+k*(envelope-peak));
        const float over=20*std::log10(std::max(envelope,1e-9f))-thresholdDb;
        const float g=std::pow(10.0f,(makeupDb-(over>0?over*slope:0))/20);
        for(std::size_t c=0;c<channels;++c)out.samples[f*channels+c]=aether::clamp(input.samples[f*channels+c]*g,-1,1);
    }
    return out;
}

AudioBuffer adsr(const AudioBuffer& input,float attack,float decay,float sustain,float release) {
    input.validate();
    sustain=level(sustain,"invalid sustain level");
    const std::size_t total=input.frames(),channels=input.channels;
    const std::size_t a=frameCount(attack,input.sampleRate),d=frameCount(decay,input.sampleRate);
    const std::size_t r=std::min(total,frameCount(release,input.sampleRate));
    AudioBuffer out=input;
    for(std::size_t f=0;f<total;++f) {
        float g=sustain;
        if(f<a)g=static_cast<float>(f)/a;
        else if(f-a<d)g=1+(sustain-1)*static_cast<float>(f-a)/d;
        if(r&&f>=total-r)g*=r==1?0:static_cast<float>(total-1-f)/(r-1);
        for(std::size_t c=0;c<channels;++c)out.samples[f*channels+c]*=g;
    }
    return out;
}

AudioBuffer crossfade(const AudioBuffer& first,const AudioBuffer& second,float seconds) {
    first.validate();second.validate();validateDuration(seconds);
    // concatenate() handles the rate/channel conversion; the overlap is then folded in.
    const AudioBuffer a=concatenate({first,silence(0,first.sampleRate,second.channels)});
    AudioBuffer b=concatenate({silence(0,first.sampleRate,first.channels),second});
    const std::size_t channels=a.channels;
    const std::size_t overlap=std::min({frameCount(seconds,a.sampleRate),a.frames(),b.frames()});
    AudioBuffer out{a.sampleRate,a.channels,std::vector<float>((a.frames()+b.frames()-overlap)*channels)};
    std::copy(a.samples.begin(),a.samples.end(),out.samples.begin());
    const std::size_t start=a.frames()-overlap;
    for(std::size_t f=0;f<b.frames();++f) {
        float fadeOut=0,fadeIn=1;
        if(f<overlap){const float t=(f+0.5f)/overlap*pi*0.5f;fadeOut=std::cos(t);fadeIn=std::sin(t);}
        for(std::size_t c=0;c<channels;++c) {
            float& target=out.samples[(start+f)*channels+c];
            target=aether::clamp(target*fadeOut+b.samples[f*channels+c]*fadeIn,-1,1);
        }
    }
    return out;
}

float peakLevel(const AudioBuffer& input) {
    float peak=0;
    for(float x:input.samples)peak=std::max(peak,std::abs(x));
    return peak;
}

float rmsLevel(const AudioBuffer& input) {
    if(input.samples.empty())return 0;
    double sum=0;
    for(float x:input.samples)sum+=static_cast<double>(x)*x;
    return static_cast<float>(std::sqrt(sum/input.samples.size()));
}

AudioBuffer spatialize(const AudioBuffer& input,aether::Vec3 source,const AudioListener& listener,
                       float reference,float maximum,float rolloff) {
    input.validate();
    if(!(reference>0&&maximum>0&&rolloff>=0))throw std::invalid_argument("invalid spatial audio distances");
    float pan=0,attenuation=0;
    spatialParameters(spatialBasis(listener),source,reference,maximum,rolloff,pan,attenuation);
    AudioBuffer out{input.sampleRate,2,std::vector<float>(input.frames()*2)};
    const float left=std::sqrt((1-pan)*0.5f)*attenuation,right=std::sqrt((1+pan)*0.5f)*attenuation;
    for(std::size_t f=0;f<input.frames();++f) {
        const float sample=monoAt(input,f);
        out.samples[f*2]=sample*left;out.samples[f*2+1]=sample*right;
    }
    return out;
}

} // namespace aetheral
