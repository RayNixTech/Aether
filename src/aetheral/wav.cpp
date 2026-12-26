#include "audio.hpp"
#include "dsp_detail.hpp"

#include <algorithm>
#include <bit>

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

AudioBuffer loadWav(const std::filesystem::path& path) {
    std::ifstream in(path,std::ios::binary);
    if(!in)throw std::runtime_error("cannot open WAV: "+path.string());
    in.seekg(0,std::ios::end);
    const auto fileSize=static_cast<std::uint64_t>(in.tellg());
    in.seekg(0);
    char riff[4]{},wave[4]{};
    in.read(riff,4);(void)readU32(in);in.read(wave,4);
    if(!in||std::string(riff,4)!="RIFF"||std::string(wave,4)!="WAVE")throw std::runtime_error("not a RIFF/WAVE file");
    std::uint16_t format=0,channels=0,bits=0;
    std::uint32_t rate=0;
    std::vector<unsigned char> data;
    while(in) {
        char id[4]{};
        in.read(id,4);
        if(!in)break;
        const std::uint32_t size=readU32(in);
        const auto start=static_cast<std::uint64_t>(in.tellg());
        // A damaged header must not make us allocate gigabytes.
        const std::uint64_t available=fileSize>start?fileSize-start:0;
        if(std::string(id,4)=="fmt ") {
            if(size<16)throw std::runtime_error("invalid WAV format chunk");
            format=readU16(in);channels=readU16(in);rate=readU32(in);
            (void)readU32(in);(void)readU16(in);bits=readU16(in);
            if(format==0xFFFE&&size>=40) { // WAVE_FORMAT_EXTENSIBLE: real format is in the sub-format GUID
                (void)readU16(in);(void)readU16(in);(void)readU32(in);
                format=readU16(in);
            }
        } else if(std::string(id,4)=="data") {
            data.resize(static_cast<std::size_t>(std::min<std::uint64_t>(size,available)));
            in.read(reinterpret_cast<char*>(data.data()),static_cast<std::streamsize>(data.size()));
        }
        const std::uint64_t next=start+size+(size&1u);
        if(next>=fileSize)break;
        in.seekg(static_cast<std::streamoff>(next));
    }
    const bool pcm=format==1&&(bits==8||bits==16||bits==24||bits==32);
    const bool floating=format==3&&(bits==32||bits==64);
    if(channels==0||rate==0||rate>static_cast<std::uint32_t>(std::numeric_limits<int>::max())||data.empty()||!(pcm||floating))
        throw std::runtime_error("unsupported WAV encoding");
    const std::size_t bytes=bits/8;
    const std::size_t count=data.size()/(bytes*channels)*channels; // whole frames only
    AudioBuffer out{static_cast<int>(rate),channels,std::vector<float>(count)};
    auto decode=[&](auto convert) {
        const unsigned char* p=data.data();
        for(std::size_t i=0;i<count;++i,p+=bytes) {
            const float v=convert(p);
            out.samples[i]=std::isfinite(v)?aether::clamp(v,-1,1):0.0f;
        }
    };
    auto word=[](const unsigned char* p) {
        return static_cast<std::uint32_t>(p[0])|(static_cast<std::uint32_t>(p[1])<<8)|
               (static_cast<std::uint32_t>(p[2])<<16)|(static_cast<std::uint32_t>(p[3])<<24);
    };
    if(floating&&bits==32)decode([&](const unsigned char* p){return std::bit_cast<float>(word(p));});
    else if(floating)decode([&](const unsigned char* p){
        const std::uint64_t q=word(p)|(static_cast<std::uint64_t>(word(p+4))<<32);
        return static_cast<float>(std::bit_cast<double>(q));});
    else if(bits==8)decode([](const unsigned char* p){return (static_cast<int>(p[0])-128)/128.0f;});
    else if(bits==16)decode([](const unsigned char* p){return static_cast<std::int16_t>(p[0]|(p[1]<<8))/32768.0f;});
    else if(bits==24)decode([](const unsigned char* p){
        std::int32_t q=p[0]|(p[1]<<8)|(p[2]<<16);
        if(q&0x800000)q|=~0xffffff;
        return q/8388608.0f;});
    else decode([&](const unsigned char* p){return static_cast<float>(static_cast<std::int32_t>(word(p))/2147483648.0);});
    out.validate();
    return out;
}

void saveWav(const std::filesystem::path& path,const AudioBuffer& buffer,WavFormat format) {
    buffer.validate();
    const std::uint32_t width=format==WavFormat::Pcm16?2:format==WavFormat::Pcm24?3:4;
    const bool floating=format==WavFormat::Float32;
    const std::uint64_t bytes64=static_cast<std::uint64_t>(buffer.samples.size())*width;
    if(buffer.channels>65535/static_cast<int>(width)||bytes64>std::numeric_limits<std::uint32_t>::max()-64)
        throw std::runtime_error("WAV is too large");
    const auto bytes=static_cast<std::uint32_t>(bytes64);
    std::vector<char> data(bytes+(bytes&1u),0);
    char* p=data.data();
    for(float x:buffer.samples) {
        std::uint32_t v=0;
        if(floating)v=std::bit_cast<std::uint32_t>(x);
        else if(width==2)v=static_cast<std::uint16_t>(detail::toPcm16(x));
        else {
            const float s=x==x?aether::clamp(x,-1,1):0.0f;
            v=static_cast<std::uint32_t>(std::lround(s*(s<0?8388608.0f:8388607.0f)));
        }
        for(std::uint32_t b=0;b<width;++b)*p++=static_cast<char>((v>>(8*b))&255);
    }
    std::ofstream out(path,std::ios::binary);
    if(!out)throw std::runtime_error("cannot create WAV: "+path.string());
    const std::uint32_t block=static_cast<std::uint32_t>(buffer.channels)*width;
    out.write("RIFF",4);writeU32(out,36+(floating?12:0)+static_cast<std::uint32_t>(data.size()));
    out.write("WAVEfmt ",8);writeU32(out,16);writeU16(out,floating?3:1);
    writeU16(out,static_cast<std::uint16_t>(buffer.channels));writeU32(out,buffer.sampleRate);
    writeU32(out,buffer.sampleRate*block);writeU16(out,static_cast<std::uint16_t>(block));
    writeU16(out,static_cast<std::uint16_t>(width*8));
    if(floating){out.write("fact",4);writeU32(out,4);writeU32(out,static_cast<std::uint32_t>(buffer.frames()));}
    out.write("data",4);writeU32(out,bytes);
    out.write(data.data(),static_cast<std::streamsize>(data.size()));
    out.flush();
    if(!out)throw std::runtime_error("failed to write WAV: "+path.string()); // e.g. disk full
}

} // namespace aetheral
