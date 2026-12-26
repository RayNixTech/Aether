#include "audio.hpp"
#include "c_api.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>
#include <chrono>
using namespace aetheral;
static bool near(float a,float b,float e){return std::abs(a-b)<=e;}
template<class F> bool throws(F f){try{f();}catch(const std::exception&){return true;}return false;}
int main(){
 auto s=sine(440,1,44100,0.5f);
 for(auto fmt:{WavFormat::Pcm16,WavFormat::Pcm24,WavFormat::Float32}){
  auto odd=trim(s,0,101.0f/44100);saveWav("t.wav",odd,fmt);auto l=loadWav("t.wav");assert(l.frames()==101);
  for(size_t i=0;i<101;++i)assert(near(l.samples[i],odd.samples[i],1e-4f));
  StreamingSound st{"t.wav"};float buf[200];assert(st.read(10,buf,200)==91);assert(near(buf[0],odd.samples[10],1e-4f));}
 {std::ofstream o("bad.wav",std::ios::binary);o.write("RIFF\x24\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x44\xac\0\0\x88\x58\1\0\2\0\x10\0data\xff\xff\xff\xff\1\0\2\0",48);}
 assert(loadWav("bad.wav").frames()==2);
 assert(throws([&]{saveWav("/dev/full",s);}));
 assert(throws([&]{lowPass(s,NAN);}));assert(throws([&]{echo(s,0.1f,NAN);}));
 assert(near(peakLevel(biquad(s,FilterType::LowPass,8000)),0.5f,0.02f));
 assert(peakLevel(trim(biquad(s,FilterType::HighPass,5000),0.5f,0.4f))<0.02f);
 for(int t=0;t<7;++t)for(float x:biquad(noise(0.2f),static_cast<FilterType>(t),1000,1,6).samples)assert(std::isfinite(x));
 assert(peakLevel(trim(compress(s,-20,20,0.001f,0.1f),0.5f,0.4f))<0.13f);
 auto env=adsr(s,0.1f,0.1f,0.5f,0.1f);assert(env.samples.front()==0&&env.samples.back()==0);
 assert(crossfade(s,s,0.25f).frames()==s.frames()*2-11025);
 assert(crossfade(pan(s,0),s,0).channels==2);
 squareBandlimited(3000,0.1f);sawtoothBandlimited(3000,0.1f);
 AudioBuffer dc{44100,1,std::vector<float>(44100,0.5f)};Sound d(dc);
 const float c=std::sqrt(0.5f)*0.5f;
 {Mixer m;Voice v=m.add(d);auto a=m.render(512);assert(near(a.samples[0],c,1e-5f));
  v.setVolume(0);auto b=m.render(512);assert(b.samples[0]>c*0.9f&&near(b.samples[1022],0,1e-6f));}
 {Mixer m;Voice v=m.add(d);v.fadeOutAndStop(0.1f);m.render(8192);assert(!v.playing()&&m.activeVoices()==0);}
 {Mixer m;Voice v=m.add(d,0);v.fadeTo(1,0.05f);auto a=m.render(4096);assert(a.samples[0]<0.01f&&near(a.samples.back(),c,1e-5f));}
 {Mixer m;Voice v=m.add(d);v.setPitch(2);m.render(11025);assert(near(v.positionSeconds(),0.5f,1e-3f));m.render(20000);assert(m.activeVoices()==0);}
 {Mixer m;Voice v=m.add(d);v.seek(0.9f);m.render(2048);assert(near(v.positionSeconds(),0.9f+2048/44100.f,1e-3f));v.setLoop(true);v.seek(5);m.render(10);assert(m.activeVoices()==1);v.setLoop(false);v.seek(5);m.render(10);assert(m.activeVoices()==0);}
 {Mixer m;Voice a=m.add(d),b=m.add(d);m.stopAll();assert(!a.playing()&&!b.playing());m.render(1);assert(m.activeVoices()==0);}
 {Mixer m(48000);for(int i=0;i<100;++i)m.add(d);m.render(1024);}
 {Sound moved=std::move(d);assert(d.audio().frames()==44100);}
 // ALSA "null" device exercises the real backend threads
 AudioOutputOptions o;o.deviceName="null";
 {Playback p(trim(s,0,0.05f),1,o);assert(p.wait(3000));}
 {Playback p(s,1,o);p.stop();}
 {Mixer m(44100,32,o);Voice v=m.play(d,0.5f,0,true);for(int i=0;i<200;++i){v.setPan((i%10)/10.f);std::this_thread::sleep_for(std::chrono::microseconds(200));}m.stop();m.start();m.stop();}
 auto* b=aetheral_sine_create(440,0.1f,44100,0.5f);assert(b);
 assert(!aetheral_buffer_create_from_samples(44100,-1,nullptr,0)&&*aetheral_last_error());
 assert(!aetheral_sine_create(-1,1,44100,1));assert(!aetheral_mixer_create(0,0));
 auto* f=aetheral_biquad(b,0,1000,0.7f,0);assert(f);assert(!aetheral_biquad(b,99,1000,0.7f,0));
 assert(aetheral_save_wav_ex("c.wav",f,2));aetheral_buffer_destroy(f);aetheral_buffer_destroy(b);
 puts("ALL TESTS PASSED");
}
