#include "audio.hpp"
#include "dsp_detail.hpp"

#include <cmath>
#include <random>
#include <stdexcept>

namespace aetheral {
using namespace detail;
namespace {
AudioBuffer makeTone(float frequency,float duration,int rate,float amplitude,int kind){
    if(!std::isfinite(frequency)||frequency<=0)throw std::invalid_argument("frequency must be positive");
    amplitude=level(amplitude,"amplitude must be finite");AudioBuffer out{rate,1,{}};const auto count=frameCount(duration,rate);out.samples.resize(count);
    for(std::size_t i=0;i<count;++i){const float phase=std::fmod(static_cast<float>(i)*frequency/rate,1.0f);float value=0;
        if(kind==0)value=std::sin(2*pi*frequency*static_cast<float>(i)/rate);
        else if(kind==1)value=phase<0.5f?1.0f:-1.0f;
        else if(kind==2)value=2*phase-1;
        else value=1-4*std::abs(phase-0.5f);
        out.samples[i]=value*amplitude;
    }return out;
}

} // namespace

void AudioBuffer::validate()const{if(sampleRate<=0||channels<=0||samples.size()%static_cast<std::size_t>(channels)!=0)throw std::invalid_argument("invalid audio buffer layout");}
AudioBuffer sine(float f,float d,int r,float a){return makeTone(f,d,r,a,0);}
AudioBuffer square(float f,float d,int r,float a){return makeTone(f,d,r,a,1);}
AudioBuffer sawtooth(float f,float d,int r,float a){return makeTone(f,d,r,a,2);}
AudioBuffer triangle(float f,float d,int r,float a){return makeTone(f,d,r,a,3);}
AudioBuffer noise(float d,int rate,float amplitude,std::uint32_t seed){amplitude=level(amplitude,"invalid amplitude");AudioBuffer out{rate,1,{}};out.samples.resize(frameCount(d,rate));std::mt19937 generator(seed);std::uniform_real_distribution<float> distribution(-amplitude,amplitude);for(auto& x:out.samples)x=distribution(generator);return out;}
AudioBuffer silence(float d,int rate,int channels){if(channels<=0)throw std::invalid_argument("channel count must be positive");AudioBuffer out{rate,channels,{}};out.samples.assign(frameCount(d,rate)*channels,0);return out;}
AudioBuffer tone(float f,float d,const std::string& waveform,int rate,float amplitude){if(waveform=="sine")return sine(f,d,rate,amplitude);if(waveform=="square")return square(f,d,rate,amplitude);if(waveform=="sawtooth")return sawtooth(f,d,rate,amplitude);if(waveform=="triangle")return triangle(f,d,rate,amplitude);throw std::invalid_argument("unknown waveform");}


} // namespace aetheral
