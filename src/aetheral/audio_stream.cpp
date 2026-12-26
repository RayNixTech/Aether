#include "audio.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace aetheral {
struct StreamingSound::Impl {
    const std::uint8_t* bytes=nullptr;
    std::size_t byteCount=0,dataOffset=0,dataBytes=0,blockAlign=0;
    int rate=0,channelCount=0,bits=0,format=0;
#ifdef _WIN32
    HANDLE file=INVALID_HANDLE_VALUE,mapping=nullptr;
#else
    int file=-1;
#endif

    explicit Impl(const std::filesystem::path& path) {
#ifdef _WIN32
        file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                         nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("cannot open streaming WAV: "+path.string());
        LARGE_INTEGER size{};
        if(!GetFileSizeEx(file,&size)||size.QuadPart<=0)fail("invalid WAV file size");
        byteCount=static_cast<std::size_t>(size.QuadPart);
        mapping=CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr);
        if(!mapping)fail("cannot create WAV file mapping");
        bytes=static_cast<const std::uint8_t*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,0));
        if(!bytes)fail("cannot map WAV file");
#else
        file=::open(path.c_str(),O_RDONLY);
        if(file<0)throw std::runtime_error("cannot open streaming WAV: "+path.string());
        struct stat info{};
        if(fstat(file,&info)!=0||info.st_size<=0)fail("invalid WAV file size");
        byteCount=static_cast<std::size_t>(info.st_size);
        void* mapping=mmap(nullptr,byteCount,PROT_READ,MAP_PRIVATE,file,0);
        if(mapping==MAP_FAILED)fail("cannot map WAV file");
        bytes=static_cast<const std::uint8_t*>(mapping);
#endif
        try {parse();}
        catch(...) {release();throw;}
    }
    ~Impl(){release();}

    [[noreturn]] void fail(const std::string& message) {
        release();throw std::runtime_error(message);
    }
    void release()noexcept {
#ifdef _WIN32
        if(bytes){UnmapViewOfFile(bytes);bytes=nullptr;}
        if(mapping){CloseHandle(mapping);mapping=nullptr;}
        if(file!=INVALID_HANDLE_VALUE){CloseHandle(file);file=INVALID_HANDLE_VALUE;}
#else
        if(bytes){munmap(const_cast<std::uint8_t*>(bytes),byteCount);bytes=nullptr;}
        if(file>=0){::close(file);file=-1;}
#endif
    }
    bool matches(std::size_t offset,const char* text)const {
        return offset+4<=byteCount&&bytes[offset]==static_cast<std::uint8_t>(text[0])&&
            bytes[offset+1]==static_cast<std::uint8_t>(text[1])&&bytes[offset+2]==static_cast<std::uint8_t>(text[2])&&
            bytes[offset+3]==static_cast<std::uint8_t>(text[3]);
    }
    std::uint16_t u16(std::size_t offset)const {
        if(offset+2>byteCount)throw std::runtime_error("truncated WAV header");
        return static_cast<std::uint16_t>(bytes[offset]|(static_cast<std::uint16_t>(bytes[offset+1])<<8));
    }
    std::uint32_t u32(std::size_t offset)const {
        if(offset+4>byteCount)throw std::runtime_error("truncated WAV header");
        return static_cast<std::uint32_t>(bytes[offset])|(static_cast<std::uint32_t>(bytes[offset+1])<<8)|
               (static_cast<std::uint32_t>(bytes[offset+2])<<16)|(static_cast<std::uint32_t>(bytes[offset+3])<<24);
    }
    void parse() {
        if(byteCount<12||!matches(0,"RIFF")||!matches(8,"WAVE"))throw std::runtime_error("streaming source must be a RIFF WAV file");
        bool haveFormat=false,haveData=false;
        std::size_t offset=12;
        while(offset+8<=byteCount) {
            const std::uint32_t chunkSize=u32(offset+4);
            const std::size_t payload=offset+8;
            if(static_cast<std::uint64_t>(payload)+chunkSize>byteCount)throw std::runtime_error("truncated WAV chunk");
            if(matches(offset,"fmt ")) {
                if(chunkSize<16)throw std::runtime_error("invalid WAV format chunk");
                format=u16(payload);channelCount=u16(payload+2);rate=static_cast<int>(u32(payload+4));
                blockAlign=u16(payload+12);bits=u16(payload+14);haveFormat=true;
                if(format==0xFFFE&&chunkSize>=40)format=u16(payload+24); // WAVE_FORMAT_EXTENSIBLE
            } else if(matches(offset,"data")) {dataOffset=payload;dataBytes=chunkSize;haveData=true;}
            const std::uint64_t next=static_cast<std::uint64_t>(payload)+chunkSize+(chunkSize&1u);
            if(next>byteCount)break;
            offset=static_cast<std::size_t>(next);
        }
        if(!haveFormat||!haveData||rate<=0||channelCount<1||channelCount>2||
           (format!=1&&format!=3)||(format==3&&bits!=32)||
           (format==1&&bits!=8&&bits!=16&&bits!=24&&bits!=32))
            throw std::runtime_error("unsupported streaming WAV format");
        const std::size_t bytesPerSample=static_cast<std::size_t>(bits/8);
        if(blockAlign!=bytesPerSample*static_cast<std::size_t>(channelCount)||blockAlign==0||dataBytes%blockAlign)
            throw std::runtime_error("invalid streaming WAV frame layout");
    }
    // Format is dispatched once per block instead of once per sample.
    void decodeBlock(std::size_t first,float* out,std::size_t count)const noexcept {
        const std::uint8_t* p=bytes+dataOffset+first*blockAlign;
        const std::size_t samples=count*static_cast<std::size_t>(channelCount),width=static_cast<std::size_t>(bits/8);
        auto run=[&](auto convert){for(std::size_t i=0;i<samples;++i,p+=width)out[i]=convert(p);};
        auto word=[](const std::uint8_t* q){return static_cast<std::uint32_t>(q[0])|(static_cast<std::uint32_t>(q[1])<<8)|
            (static_cast<std::uint32_t>(q[2])<<16)|(static_cast<std::uint32_t>(q[3])<<24);};
        if(format==3)run([&](const std::uint8_t* q){const float v=std::bit_cast<float>(word(q));return std::isfinite(v)?std::clamp(v,-1.0f,1.0f):0.0f;});
        else if(bits==8)run([](const std::uint8_t* q){return (static_cast<int>(q[0])-128)/128.0f;});
        else if(bits==16)run([](const std::uint8_t* q){return static_cast<std::int16_t>(q[0]|(q[1]<<8))/32768.0f;});
        else if(bits==24)run([](const std::uint8_t* q){std::int32_t v=q[0]|(q[1]<<8)|(q[2]<<16);if(v&0x800000)v|=~0xffffff;return v/8388608.0f;});
        else run([&](const std::uint8_t* q){return static_cast<std::int32_t>(word(q))/2147483648.0f;});
    }
    float read(std::size_t frame,int channel)const {
        if(frame>=dataBytes/blockAlign||channel<0||channel>=channelCount)throw std::out_of_range("streaming WAV sample index out of range");
        const std::size_t at=dataOffset+frame*blockAlign+static_cast<std::size_t>(channel)*(bits/8);
        if(format==3) {
            const float value=std::bit_cast<float>(u32(at));
            return std::isfinite(value)?std::clamp(value,-1.0f,1.0f):0.0f;
        }
        if(bits==8)return (static_cast<int>(bytes[at])-128)/128.0f;
        if(bits==16) {
            const auto value=static_cast<std::int16_t>(u16(at));return static_cast<float>(value)/32768.0f;
        }
        if(bits==24) {
            std::int32_t value=static_cast<std::int32_t>(bytes[at])|
                (static_cast<std::int32_t>(bytes[at+1])<<8)|(static_cast<std::int32_t>(bytes[at+2])<<16);
            if(value&0x800000)value|=~0xffffff;
            return static_cast<float>(value)/8388608.0f;
        }
        return static_cast<float>(static_cast<std::int32_t>(u32(at)))/2147483648.0f;
    }
};

StreamingSound::StreamingSound(const std::filesystem::path& path):impl(std::make_shared<Impl>(path)){}
int StreamingSound::sampleRate()const noexcept{return impl?impl->rate:0;}
int StreamingSound::channels()const noexcept{return impl?impl->channelCount:0;}
std::size_t StreamingSound::frames()const noexcept{return impl?impl->dataBytes/impl->blockAlign:0;}
std::size_t StreamingSound::read(std::size_t first,float* destination,std::size_t count)const noexcept {
    if(!impl||!destination||first>=frames())return 0;
    count=std::min(count,frames()-first);
    impl->decodeBlock(first,destination,count);
    return count;
}
float StreamingSound::sample(std::size_t frame,int channel)const {
    if(!impl)throw std::logic_error("streaming sound is empty");
    return impl->read(frame,channel);
}
} // namespace aetheral
