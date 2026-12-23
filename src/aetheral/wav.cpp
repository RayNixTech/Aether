#include "audio.hpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>

namespace aetheral {
namespace {
std::uint16_t readU16(std::istream& in){unsigned char b[2]{};in.read(reinterpret_cast<char*>(b),2);if(!in)throw std::runtime_error("truncated WAV header");return static_cast<std::uint16_t>(b[0]|(b[1]<<8));}
std::uint32_t readU32(std::istream& in){unsigned char b[4]{};in.read(reinterpret_cast<char*>(b),4);if(!in)throw std::runtime_error("truncated WAV header");return static_cast<std::uint32_t>(b[0])|(static_cast<std::uint32_t>(b[1])<<8)|(static_cast<std::uint32_t>(b[2])<<16)|(static_cast<std::uint32_t>(b[3])<<24);}
void writeU16(std::ostream& out,std::uint16_t v){out.put(static_cast<char>(v&255));out.put(static_cast<char>((v>>8)&255));}
void writeU32(std::ostream& out,std::uint32_t v){for(int i=0;i<4;++i)out.put(static_cast<char>((v>>(8*i))&255));}

} // namespace

AudioBuffer loadWav(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("cannot open WAV: "+path.string());char riff[4]{},wave[4]{};in.read(riff,4);(void)readU32(in);in.read(wave,4);if(std::string(riff,4)!="RIFF"||std::string(wave,4)!="WAVE")throw std::runtime_error("not a RIFF/WAVE file");
    std::uint16_t format=0,channels=0,bits=0;std::uint32_t rate=0;std::vector<unsigned char> data;while(in){char id[4]{};in.read(id,4);if(!in)break;const auto size=readU32(in);if(std::string(id,4)=="fmt "){format=readU16(in);channels=readU16(in);rate=readU32(in);(void)readU32(in);(void)readU16(in);bits=readU16(in);if(size>16)in.seekg(size-16,std::ios::cur);}else if(std::string(id,4)=="data"){data.resize(size);in.read(reinterpret_cast<char*>(data.data()),size);}else in.seekg(size,std::ios::cur);if(size&1)in.seekg(1,std::ios::cur);}
    if(channels==0||rate==0||rate>static_cast<std::uint32_t>(std::numeric_limits<int>::max())||data.empty()||!((format==1&&(bits==8||bits==16||bits==24||bits==32))||(format==3&&bits==32)))throw std::runtime_error("unsupported WAV encoding");
    const int bytes=bits/8;AudioBuffer out{static_cast<int>(rate),channels,std::vector<float>(data.size()/bytes)};for(std::size_t i=0;i<out.samples.size();++i){const auto* p=&data[i*bytes];float v=0;if(format==3)std::memcpy(&v,p,4);else if(bits==8)v=(static_cast<int>(p[0])-128)/128.0f;else if(bits==16){std::int16_t q=static_cast<std::int16_t>(p[0]|(p[1]<<8));v=q/32768.0f;}else if(bits==24){std::int32_t q=static_cast<std::int32_t>(p[0])|(static_cast<std::int32_t>(p[1])<<8)|(static_cast<std::int32_t>(p[2])<<16);if(q&0x800000)q|=~0xffffff;v=q/8388608.0f;}else{const std::uint32_t word=static_cast<std::uint32_t>(p[0])|(static_cast<std::uint32_t>(p[1])<<8)|(static_cast<std::uint32_t>(p[2])<<16)|(static_cast<std::uint32_t>(p[3])<<24);const std::int64_t signedValue=(word&0x80000000u)?static_cast<std::int64_t>(word)-(std::int64_t{1}<<32):word;v=static_cast<float>(signedValue/2147483648.0);}out.samples[i]=aether::clamp(v,-1,1);}out.validate();return out;}
void saveWav(const std::filesystem::path& path,const AudioBuffer& buffer){buffer.validate();if(buffer.channels>65535||buffer.frames()>std::numeric_limits<std::uint32_t>::max()/buffer.channels/2)throw std::runtime_error("WAV is too large");std::ofstream out(path,std::ios::binary);if(!out)throw std::runtime_error("cannot create WAV: "+path.string());const auto bytes=static_cast<std::uint32_t>(buffer.samples.size()*2);out.write("RIFF",4);writeU32(out,36+bytes);out.write("WAVEfmt ",8);writeU32(out,16);writeU16(out,1);writeU16(out,static_cast<std::uint16_t>(buffer.channels));writeU32(out,buffer.sampleRate);writeU32(out,buffer.sampleRate*buffer.channels*2);writeU16(out,static_cast<std::uint16_t>(buffer.channels*2));writeU16(out,16);out.write("data",4);writeU32(out,bytes);for(float x:buffer.samples){auto v=static_cast<std::int16_t>(std::lround(aether::clamp(x,-1,1)*(x<0?32768:32767)));writeU16(out,static_cast<std::uint16_t>(v));}}


} // namespace aetheral
