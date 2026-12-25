#include "assets.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <setjmp.h>
#include <sstream>
#include <stdexcept>
#include <utility>

#ifdef AETHERGL_HAS_PNG
#include <png.h>
#endif
#ifdef AETHERGL_HAS_JPEG
extern "C" {
#include <jpeglib.h>
}
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#include <wincodec.h>
#endif

namespace aethergl {
namespace {
std::vector<std::string> tokens(std::string line) {
    if (const auto hash=line.find('#'); hash!=std::string::npos) line.resize(hash);
    std::istringstream input(line);
    std::vector<std::string> out;
    std::string item;
    while (input>>item) out.push_back(item);
    return out;
}

std::string readPpmToken(std::istream& input) {
    std::string value;
    char ch = 0;
    while (input.get(ch)) {
        if (std::isspace(static_cast<unsigned char>(ch)))
            continue;
        if (ch == '#') {
            input.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            continue;
        }
        value.push_back(ch);
        break;
    }
    if (value.empty())
        throw std::runtime_error("truncated PPM header");

    while (input.get(ch)) {
        if (std::isspace(static_cast<unsigned char>(ch))) {
            if (ch == '\r' && input.peek() == '\n')
                input.get();
            break;
        }
        value.push_back(ch);
    }
    return value;
}

float parseFloat(const std::string& value, const std::filesystem::path& path, int line) {
    try { return std::stof(value); }
    catch (...) { throw std::runtime_error(path.string()+":"+std::to_string(line)+": invalid number"); }
}

#ifdef _WIN32
template<class T> struct ComRelease {
    T* pointer=nullptr;
    ~ComRelease(){if(pointer)pointer->Release();}
    T** put(){if(pointer){pointer->Release();pointer=nullptr;}return &pointer;}
    T* operator->() const{return pointer;}
};

Texture loadWicTexture(const std::filesystem::path& path) {
    const HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(init)&&init!=RPC_E_CHANGED_MODE)throw std::runtime_error("could not initialize Windows image decoder");
    struct Uninitialize { bool active;~Uninitialize(){if(active)CoUninitialize();} } uninitialize{SUCCEEDED(init)};
    ComRelease<IWICImagingFactory> factory;
    HRESULT hr=CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.put()));
    if(FAILED(hr))throw std::runtime_error("could not create Windows image decoder");
    ComRelease<IWICBitmapDecoder> decoder;
    hr=factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,
                                           WICDecodeMetadataCacheOnLoad,decoder.put());
    if(FAILED(hr))throw std::runtime_error("could not open PNG/JPEG texture: "+path.string());
    ComRelease<IWICBitmapFrameDecode> frame;
    hr=decoder->GetFrame(0,frame.put());
    if(FAILED(hr))throw std::runtime_error("could not read PNG/JPEG frame: "+path.string());
    UINT width=0,height=0;
    hr=frame->GetSize(&width,&height);
    if(FAILED(hr)||width==0||height==0||width>static_cast<UINT>(std::numeric_limits<int>::max())||
       height>static_cast<UINT>(std::numeric_limits<int>::max()))
        throw std::runtime_error("invalid PNG/JPEG dimensions: "+path.string());
    const std::uint64_t stride64=static_cast<std::uint64_t>(width)*4;
    const std::uint64_t bytes64=stride64*height;
    if(stride64>std::numeric_limits<UINT>::max()||bytes64>std::numeric_limits<UINT>::max())
        throw std::runtime_error("PNG/JPEG texture is too large: "+path.string());
    ComRelease<IWICFormatConverter> converter;
    hr=factory->CreateFormatConverter(converter.put());
    if(FAILED(hr))throw std::runtime_error("could not convert PNG/JPEG pixel format");
    hr=converter->Initialize(frame.pointer,GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,
                             nullptr,0.0,WICBitmapPaletteTypeCustom);
    if(FAILED(hr))throw std::runtime_error("unsupported PNG/JPEG pixel format: "+path.string());
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(bytes64));
    hr=converter->CopyPixels(nullptr,static_cast<UINT>(stride64),static_cast<UINT>(bytes64),bytes.data());
    if(FAILED(hr))throw std::runtime_error("could not decode PNG/JPEG pixels: "+path.string());
    std::vector<Color> pixels(static_cast<std::size_t>(width)*height);
    for(std::size_t i=0;i<pixels.size();++i)
        pixels[i]={bytes[i*4],bytes[i*4+1],bytes[i*4+2],bytes[i*4+3]};
    return Texture(static_cast<int>(width),static_cast<int>(height),std::move(pixels));
}
#endif

#ifdef AETHERGL_HAS_PNG
struct PngImageGuard {
    png_image image{};
    ~PngImageGuard(){png_image_free(&image);}
};

Texture loadPngTexture(const std::filesystem::path& path) {
    PngImageGuard guard;
    auto& image=guard.image;
    image.version=PNG_IMAGE_VERSION;
    const std::string filename=path.string();
    if(!png_image_begin_read_from_file(&image,filename.c_str()))
        throw std::runtime_error("could not open PNG texture: "+filename+": "+image.message);
    if(image.width==0||image.height==0||image.width>static_cast<png_uint_32>(std::numeric_limits<int>::max())||
       image.height>static_cast<png_uint_32>(std::numeric_limits<int>::max()))
        throw std::runtime_error("invalid PNG dimensions: "+filename);
    const std::size_t width=image.width,height=image.height;
    if(width>std::numeric_limits<std::size_t>::max()/height||
       width*height>std::numeric_limits<std::size_t>::max()/sizeof(Color))
        throw std::runtime_error("PNG texture is too large: "+filename);
    image.format=PNG_FORMAT_RGBA;
    std::vector<std::uint8_t> bytes(PNG_IMAGE_SIZE(image));
    if(!png_image_finish_read(&image,nullptr,bytes.data(),0,nullptr))
        throw std::runtime_error("could not decode PNG texture: "+filename+": "+image.message);
    const std::size_t count=width*height;
    std::vector<Color> pixels(count);
    for(std::size_t i=0;i<count;++i)
        pixels[i]={bytes[i*4],bytes[i*4+1],bytes[i*4+2],bytes[i*4+3]};
    return Texture(static_cast<int>(image.width),static_cast<int>(image.height),std::move(pixels));
}
#endif

#ifdef AETHERGL_HAS_JPEG
struct JpegErrorState {
    jpeg_error_mgr manager{};
    jmp_buf jump{};
    char message[JMSG_LENGTH_MAX]{};
    bool created=false;
    unsigned char* pixels=nullptr;
};

void jpegFailure(j_common_ptr decoder) {
    auto* state=reinterpret_cast<JpegErrorState*>(decoder->err);
    (*decoder->err->format_message)(decoder,state->message);
    longjmp(state->jump,1);
}

Texture loadJpegTexture(const std::filesystem::path& path) {
    const std::string filename=path.string();
    std::FILE* file=std::fopen(filename.c_str(),"rb");
    if(!file)throw std::runtime_error("could not open JPEG texture: "+filename);
    auto state=std::make_unique<JpegErrorState>();
    auto decoder=std::make_unique<jpeg_decompress_struct>();
    decoder->err=jpeg_std_error(&state->manager);
    state->manager.error_exit=jpegFailure;
    if(setjmp(state->jump)) {
        if(state->created)jpeg_destroy_decompress(decoder.get());
        std::free(state->pixels);
        std::fclose(file);
        throw std::runtime_error("could not decode JPEG texture: "+filename+": "+state->message);
    }
    state->created=true;
    jpeg_create_decompress(decoder.get());
    jpeg_stdio_src(decoder.get(),file);
    jpeg_read_header(decoder.get(),TRUE);
    decoder->out_color_space=JCS_RGB;
    jpeg_start_decompress(decoder.get());
    if(decoder->output_width==0||decoder->output_height==0||
       decoder->output_width>static_cast<JDIMENSION>(std::numeric_limits<int>::max())||
       decoder->output_height>static_cast<JDIMENSION>(std::numeric_limits<int>::max())||
       decoder->output_components!=3) {
        jpeg_destroy_decompress(decoder.get());state->created=false;std::fclose(file);
        throw std::runtime_error("invalid JPEG dimensions or pixel format: "+filename);
    }
    const std::size_t width=decoder->output_width,height=decoder->output_height;
    if(width>std::numeric_limits<std::size_t>::max()/3||height>std::numeric_limits<std::size_t>::max()/(width*3)) {
        jpeg_destroy_decompress(decoder.get());state->created=false;std::fclose(file);
        throw std::runtime_error("JPEG texture is too large: "+filename);
    }
    if(width>std::numeric_limits<std::size_t>::max()/sizeof(Color)||
       height>std::numeric_limits<std::size_t>::max()/(width*sizeof(Color))) {
        jpeg_destroy_decompress(decoder.get());state->created=false;std::fclose(file);
        throw std::runtime_error("JPEG texture is too large: "+filename);
    }
    const std::size_t stride=width*3,totalBytes=stride*height;
    state->pixels=static_cast<unsigned char*>(std::malloc(totalBytes));
    if(!state->pixels) {
        jpeg_destroy_decompress(decoder.get());state->created=false;std::fclose(file);
        throw std::bad_alloc();
    }
    while(decoder->output_scanline<decoder->output_height) {
        JSAMPROW row=state->pixels+static_cast<std::size_t>(decoder->output_scanline)*stride;
        if(jpeg_read_scanlines(decoder.get(),&row,1)!=1) {
            jpeg_destroy_decompress(decoder.get());state->created=false;std::fclose(file);
            std::free(state->pixels);state->pixels=nullptr;
            throw std::runtime_error("could not read JPEG scanline: "+filename);
        }
    }
    jpeg_finish_decompress(decoder.get());
    jpeg_destroy_decompress(decoder.get());state->created=false;
    std::fclose(file);
    std::unique_ptr<unsigned char,decltype(&std::free)> bytes(state->pixels,&std::free);
    state->pixels=nullptr;
    std::vector<Color> pixels(width*height);
    for(std::size_t i=0;i<pixels.size();++i)
        pixels[i]={bytes.get()[i*3],bytes.get()[i*3+1],bytes.get()[i*3+2],255};
    return Texture(static_cast<int>(width),static_cast<int>(height),std::move(pixels));
}
#endif

} // namespace

Texture loadTexture(const std::filesystem::path& path) {
    std::string extension=path.extension().string();
    std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    if(extension==".png") {
#ifdef _WIN32
        return loadWicTexture(path);
#elif defined(AETHERGL_HAS_PNG)
        return loadPngTexture(path);
#else
        throw std::runtime_error("PNG loading needs libpng development files at build time");
#endif
    }
    if(extension==".jpg"||extension==".jpeg") {
#ifdef _WIN32
        return loadWicTexture(path);
#elif defined(AETHERGL_HAS_JPEG)
        return loadJpegTexture(path);
#else
        throw std::runtime_error("JPEG loading needs libjpeg development files at build time");
#endif
    }
    std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("cannot open texture: "+path.string());
    const std::string magic=readPpmToken(in);
    if(magic!="P6"&&magic!="P3")throw std::runtime_error("unsupported texture format; PPM is always available, PNG/JPEG depend on platform decoder support");
    const int width=std::stoi(readPpmToken(in));
    const int height=std::stoi(readPpmToken(in));
    const int maxValue=std::stoi(readPpmToken(in));
    if(width<=0||height<=0||maxValue<=0||maxValue>255)throw std::runtime_error("invalid PPM texture header");
    std::vector<Color> data(static_cast<std::size_t>(width)*height);
    if(magic=="P6")for(auto& c:data){unsigned char rgb[3]{};in.read(reinterpret_cast<char*>(rgb),3);if(!in)throw std::runtime_error("truncated PPM image");c={static_cast<std::uint8_t>(rgb[0]*255/maxValue),static_cast<std::uint8_t>(rgb[1]*255/maxValue),static_cast<std::uint8_t>(rgb[2]*255/maxValue),255};}
    else for(auto& c:data){int r,g,b;if(!(in>>r>>g>>b))throw std::runtime_error("truncated PPM image");c={static_cast<std::uint8_t>(r*255/maxValue),static_cast<std::uint8_t>(g*255/maxValue),static_cast<std::uint8_t>(b*255/maxValue),255};}
    return Texture(width,height,std::move(data));
}

std::map<std::string,Material> loadMTL(const std::filesystem::path& path) {
    std::ifstream in(path);if(!in)throw std::runtime_error("cannot open material library: "+path.string());
    std::map<std::string,Material> result;Material current;std::string name,line;int lineNumber=0;
    auto finish=[&]{if(!name.empty())result[name]=current;};
    while(std::getline(in,line)){++lineNumber;auto t=tokens(line);if(t.empty())continue;
        if(t[0]=="newmtl"){finish();name.clear();for(std::size_t i=1;i<t.size();++i){if(i>1)name+=' ';name+=t[i];}current=Material{};}
        else if((t[0]=="Kd"||t[0]=="Ks"||t[0]=="Ke"||t[0]=="Ka")&&t.size()>=4){Vec3 v{parseFloat(t[1],path,lineNumber),parseFloat(t[2],path,lineNumber),parseFloat(t[3],path,lineNumber)};
            if(t[0]=="Kd")current.color={v.x,v.y,v.z,current.color.w};else if(t[0]=="Ks")current.specular=v;else if(t[0]=="Ke")current.emissive=v;else current.ambient=(v.x+v.y+v.z)/3.0f;}
        else if((t[0]=="Ns"||t[0]=="Pr"||t[0]=="Pm"||t[0]=="d"||t[0]=="Tr")&&t.size()>1){float v=parseFloat(t[1],path,lineNumber);if(t[0]=="Ns")current.shininess=std::max(1.0f,v);else if(t[0]=="Pr")current.roughness=aether::clamp(v,0.04f,1.0f);else if(t[0]=="Pm")current.metallic=aether::clamp(v,0.0f,1.0f);else {current.color.w=aether::clamp(t[0]=="Tr"?1-v:v,0.0f,1.0f);if(current.color.w<0.999f)current.alphaMode=AlphaMode::Blend;}}
        else if(t[0]=="map_Kd"&&t.size()>1){current.texturePath=path.parent_path()/t.back();current.texture=std::make_shared<Texture>(loadTexture(current.texturePath));}
        else if(t[0]=="map_Ke"&&t.size()>1)current.emissionTexture=std::make_shared<Texture>(loadTexture(path.parent_path()/t.back()));
        else if((t[0]=="map_Bump"||t[0]=="bump"||t[0]=="norm")&&t.size()>1){current.normalTexture=std::make_shared<Texture>(loadTexture(path.parent_path()/t.back()));current.normalTexture->colorSpace=Texture::ColorSpace::Linear;current.normalTexture->generateMipmaps();}
    }
    finish();return result;
}

Mesh loadOBJ(const std::filesystem::path& path) {
    std::ifstream in(path);if(!in)throw std::runtime_error("cannot open OBJ: "+path.string());
    std::vector<Vec3> sourcePositions,sourceNormals;std::vector<Vec2> sourceUVs;
    Mesh mesh;std::vector<std::filesystem::path> libraries;std::string activeMaterial,line;int lineNumber=0;
    auto resolve=[&](const std::string& text,std::size_t count){int index=std::stoi(text);int actual=index>0?index-1:static_cast<int>(count)+index;if(actual<0||actual>=static_cast<int>(count))throw std::runtime_error(path.string()+":"+std::to_string(lineNumber)+": OBJ index out of bounds");return static_cast<std::size_t>(actual);};
    while(std::getline(in,line)){++lineNumber;auto t=tokens(line);if(t.empty())continue;
        try {
            if(t[0]=="v"&&t.size()>=4)sourcePositions.emplace_back(parseFloat(t[1],path,lineNumber),parseFloat(t[2],path,lineNumber),parseFloat(t[3],path,lineNumber));
            else if(t[0]=="vt"&&t.size()>=3)sourceUVs.emplace_back(parseFloat(t[1],path,lineNumber),1-parseFloat(t[2],path,lineNumber));
            else if(t[0]=="vn"&&t.size()>=4)sourceNormals.emplace_back(parseFloat(t[1],path,lineNumber),parseFloat(t[2],path,lineNumber),parseFloat(t[3],path,lineNumber));
            else if(t[0]=="mtllib"&&t.size()>1)for(std::size_t i=1;i<t.size();++i)libraries.push_back(path.parent_path()/t[i]);
            else if(t[0]=="usemtl"&&t.size()>1){activeMaterial.clear();for(std::size_t i=1;i<t.size();++i){if(i>1)activeMaterial+=' ';activeMaterial+=t[i];}}
            else if(t[0]=="f"&&t.size()>=4){
                struct Corner { std::size_t p; std::optional<std::size_t> uv,n; };
                std::vector<Corner> corners;
                for(std::size_t i=1;i<t.size();++i){std::stringstream part(t[i]);std::string p,u,n;std::getline(part,p,'/');std::getline(part,u,'/');std::getline(part,n,'/');
                    Corner corner{resolve(p,sourcePositions.size()),std::nullopt,std::nullopt};
                    if(!u.empty())corner.uv=resolve(u,sourceUVs.size());if(!n.empty())corner.n=resolve(n,sourceNormals.size());corners.push_back(corner);
                }
                const Vec3 flat=aether::normalized(aether::cross(sourcePositions[corners[1].p]-sourcePositions[corners[0].p],sourcePositions[corners[2].p]-sourcePositions[corners[0].p]));
                std::vector<std::uint32_t> face;
                for(const Corner& corner:corners){face.push_back(static_cast<std::uint32_t>(mesh.positions.size()));
                    mesh.positions.push_back(sourcePositions[corner.p]);mesh.uvs.push_back(corner.uv?sourceUVs[*corner.uv]:Vec2{});
                    mesh.normals.push_back(corner.n?sourceNormals[*corner.n]:flat);mesh.colors.emplace_back(1.0f,1.0f,1.0f,1.0f);
                }
                for(std::size_t i=1;i+1<face.size();++i){mesh.triangles.push_back({face[0],face[i],face[i+1]});mesh.materialIds.push_back(activeMaterial);}
            }
        } catch(const std::exception& e){throw std::runtime_error(path.string()+":"+std::to_string(lineNumber)+": "+e.what());}
    }
    if(mesh.triangles.empty())throw std::runtime_error("OBJ contains no triangle faces: "+path.string());
    for(const auto& library:libraries){auto materials=loadMTL(library);mesh.materials.insert(materials.begin(),materials.end());}
    return mesh;
}


} // namespace aethergl
