#include "audio.hpp"
#include "dsp_detail.hpp"

#include <cmath>
#include <random>
#include <stdexcept>

namespace aetheral {
using namespace detail;
namespace {
// Corrects the step discontinuity of a naive oscillator around phase 0.
float polyBlep(double phase,double step) {
    if(phase<step){const double t=phase/step;return static_cast<float>(t+t-t*t-1);}
    if(phase>1-step){const double t=(phase-1)/step;return static_cast<float>(t*t+t+t+1);}
    return 0;
}

enum class Wave {Sine,Square,Saw,Triangle,BlSquare,BlSaw};

AudioBuffer makeTone(float frequency,float duration,int rate,float amplitude,Wave wave) {
    if(!std::isfinite(frequency)||frequency<=0)throw std::invalid_argument("frequency must be positive");
    amplitude=level(amplitude,"amplitude must be finite");
    AudioBuffer out{rate,1,{}};
    out.samples.resize(frameCount(duration,rate));
    const double step=static_cast<double>(frequency)/rate;
    for(std::size_t i=0;i<out.samples.size();++i) {
        // double keeps long tones in tune (float loses precision after a few seconds)
        const double cycles=static_cast<double>(i)*frequency/rate;
        const double phase=cycles-std::floor(cycles);
        const float p=static_cast<float>(phase);
        float value=0;
        switch(wave) {
            case Wave::Sine: value=std::sin(2*pi*p);break;
            case Wave::Square: value=phase<0.5?1.0f:-1.0f;break;
            case Wave::Saw: value=2*p-1;break;
            case Wave::Triangle: value=1-4*std::abs(p-0.5f);break;
            case Wave::BlSquare: value=(phase<0.5?1.0f:-1.0f)+polyBlep(phase,step)-polyBlep(std::fmod(phase+0.5,1.0),step);break;
            case Wave::BlSaw: value=2*p-1-polyBlep(phase,step);break;
        }
        out.samples[i]=value*amplitude;
    }
    return out;
}

} // namespace

void AudioBuffer::validate()const{if(sampleRate<=0||channels<=0||samples.size()%static_cast<std::size_t>(channels)!=0)throw std::invalid_argument("invalid audio buffer layout");}
AudioBuffer sine(float f,float d,int r,float a){return makeTone(f,d,r,a,Wave::Sine);}
AudioBuffer square(float f,float d,int r,float a){return makeTone(f,d,r,a,Wave::Square);}
AudioBuffer sawtooth(float f,float d,int r,float a){return makeTone(f,d,r,a,Wave::Saw);}
AudioBuffer triangle(float f,float d,int r,float a){return makeTone(f,d,r,a,Wave::Triangle);}
AudioBuffer squareBandlimited(float f,float d,int r,float a){return makeTone(f,d,r,a,Wave::BlSquare);}
AudioBuffer sawtoothBandlimited(float f,float d,int r,float a){return makeTone(f,d,r,a,Wave::BlSaw);}
AudioBuffer noise(float d,int rate,float amplitude,std::uint32_t seed){amplitude=level(amplitude,"invalid amplitude");AudioBuffer out{rate,1,{}};out.samples.resize(frameCount(d,rate));std::mt19937 generator(seed);std::uniform_real_distribution<float> distribution(-amplitude,amplitude);for(auto& x:out.samples)x=distribution(generator);return out;}
AudioBuffer silence(float d,int rate,int channels){if(channels<=0)throw std::invalid_argument("channel count must be positive");AudioBuffer out{rate,channels,{}};out.samples.assign(frameCount(d,rate)*channels,0);return out;}
AudioBuffer tone(float f,float d,const std::string& waveform,int rate,float amplitude){if(waveform=="sine")return sine(f,d,rate,amplitude);if(waveform=="square")return square(f,d,rate,amplitude);if(waveform=="sawtooth")return sawtooth(f,d,rate,amplitude);if(waveform=="triangle")return triangle(f,d,rate,amplitude);throw std::invalid_argument("unknown waveform");}


} // namespace aetheral
