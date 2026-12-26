#pragma once

#include <aethergl/types.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace aethergl {

enum class BufferUsage : std::uint32_t {
    None=0,
    Vertex=1u<<0,
    Index=1u<<1,
    Uniform=1u<<2,
    Storage=1u<<3,
    Indirect=1u<<4,
    TransferSource=1u<<5,
    TransferDestination=1u<<6
};

constexpr BufferUsage operator|(BufferUsage left,BufferUsage right) {
    return static_cast<BufferUsage>(static_cast<std::uint32_t>(left)|static_cast<std::uint32_t>(right));
}
constexpr BufferUsage operator&(BufferUsage left,BufferUsage right) {
    return static_cast<BufferUsage>(static_cast<std::uint32_t>(left)&static_cast<std::uint32_t>(right));
}
constexpr bool hasUsage(BufferUsage value,BufferUsage usage) {
    return (value&usage)==usage;
}

enum class ImageUsage : std::uint32_t {
    None=0,
    Sampled=1u<<0,
    ColorAttachment=1u<<1,
    DepthStencilAttachment=1u<<2,
    Storage=1u<<3,
    TransferSource=1u<<4,
    TransferDestination=1u<<5
};
enum class ImageAspect { Color, Depth, Stencil };
enum class ImageFormat { Rgba8Unorm, Rgba32Float, Depth32Float, Stencil8 };

constexpr ImageUsage operator|(ImageUsage left,ImageUsage right) {
    return static_cast<ImageUsage>(static_cast<std::uint32_t>(left)|static_cast<std::uint32_t>(right));
}
constexpr ImageUsage operator&(ImageUsage left,ImageUsage right) {
    return static_cast<ImageUsage>(static_cast<std::uint32_t>(left)&static_cast<std::uint32_t>(right));
}
constexpr bool hasUsage(ImageUsage value,ImageUsage usage) {
    return (value&usage)==usage;
}
constexpr bool hasAnyUsage(ImageUsage value,ImageUsage usages) {
    return (value&usages)!=ImageUsage::None;
}

class Image {
public:
    Image(std::shared_ptr<Framebuffer> backing,ImageAspect imageAspect,ImageUsage imageUsage)
        :storage(std::move(backing)),imageAspect(imageAspect),imageUsage(imageUsage) { validate(); }
    int width() const noexcept { return storage?storage->width:0; }
    int height() const noexcept { return storage?storage->height:0; }
    unsigned sampleCount() const noexcept { return storage?storage->sampleCount:0; }
    ImageAspect aspect() const noexcept { return imageAspect; }
    ImageUsage usage() const noexcept { return imageUsage; }
    ImageFormat format() const {
        validate();
        if(imageAspect==ImageAspect::Color)return storage->hasHDR()?ImageFormat::Rgba32Float:ImageFormat::Rgba8Unorm;
        return imageAspect==ImageAspect::Depth?ImageFormat::Depth32Float:ImageFormat::Stencil8;
    }
    void validate() const {
        if(!storage||imageUsage==ImageUsage::None)throw std::invalid_argument("image needs framebuffer storage and usage flags");
        if(storage->width<=0||storage->height<=0||
           (storage->sampleCount!=1&&storage->sampleCount!=2&&storage->sampleCount!=4&&storage->sampleCount!=8))
            throw std::invalid_argument("image has invalid framebuffer dimensions or sample count");
        if(imageAspect!=ImageAspect::Color&&imageAspect!=ImageAspect::Depth&&imageAspect!=ImageAspect::Stencil)
            throw std::invalid_argument("invalid image aspect");
        const std::size_t imageWidth=static_cast<std::size_t>(storage->width);
        const std::size_t imageHeight=static_cast<std::size_t>(storage->height);
        if(imageWidth>std::numeric_limits<std::size_t>::max()/imageHeight)
            throw std::length_error("image dimensions exceed addressable storage");
        const std::size_t count=imageWidth*imageHeight;
        if(count>std::numeric_limits<std::size_t>::max()/storage->sampleCount||
           storage->pixels.size()!=count||storage->depth.size()!=count||
           storage->stencil.size()!=count*storage->sampleCount||
           (storage->hasHDR()?storage->hdrPixels.size()!=count:!storage->hdrPixels.empty())||
           (storage->sampleCount>1&&storage->multisampleDepth.size()!=count*storage->sampleCount)||
           (storage->sampleCount>1&&storage->hasHDR()&&storage->multisampleHDRPixels.size()!=count*storage->sampleCount)||
           (storage->sampleCount>1&&!storage->hasHDR()&&storage->multisamplePixels.size()!=count*storage->sampleCount)||
           (storage->sampleCount==1&&(!storage->multisampleHDRPixels.empty()||
                                     !storage->multisamplePixels.empty()||!storage->multisampleDepth.empty())))
            throw std::invalid_argument("image framebuffer storage does not match its dimensions");
    }
    Vec4 readColor(int x,int y,unsigned sample=0) const {
        requireAspect(ImageAspect::Color);
        requireAnyUsage(ImageUsage::Sampled|ImageUsage::TransferSource);
        return storage->sampleColorAt(pixelIndex(x,y),sample);
    }
    void writeColor(int x,int y,Vec4 color,unsigned sample=0) {
        requireAspect(ImageAspect::Color);
        requireAnyUsage(ImageUsage::ColorAttachment|ImageUsage::Storage|ImageUsage::TransferDestination);
        storage->setSampleColor(pixelIndex(x,y),sample,color);
    }
    float readDepth(int x,int y,unsigned sample=0) const {
        requireAspect(ImageAspect::Depth);
        requireAnyUsage(ImageUsage::DepthStencilAttachment|ImageUsage::Sampled|ImageUsage::TransferSource);
        return storage->sampleDepthAt(pixelIndex(x,y),sample);
    }
    void writeDepth(int x,int y,float value,unsigned sample=0) {
        requireAspect(ImageAspect::Depth);
        requireAnyUsage(ImageUsage::DepthStencilAttachment|ImageUsage::Storage|ImageUsage::TransferDestination);
        storage->setSampleDepth(pixelIndex(x,y),sample,value);
    }
    std::uint8_t readStencil(int x,int y,unsigned sample=0) const {
        requireAspect(ImageAspect::Stencil);
        requireAnyUsage(ImageUsage::DepthStencilAttachment|ImageUsage::Sampled|ImageUsage::TransferSource);
        return storage->stencilAt(pixelIndex(x,y),sample);
    }
    void writeStencil(int x,int y,std::uint8_t value,unsigned sample=0) {
        requireAspect(ImageAspect::Stencil);
        requireAnyUsage(ImageUsage::DepthStencilAttachment|ImageUsage::Storage|ImageUsage::TransferDestination);
        storage->setStencil(pixelIndex(x,y),sample,value);
    }
    Vec4 sampleColor(Vec2 uv) const {
        requireAspect(ImageAspect::Color);requireUsage(ImageUsage::Sampled);
        if(!std::isfinite(uv.x)||!std::isfinite(uv.y))throw std::invalid_argument("image coordinates must be finite");
        const float u=std::clamp(uv.x,0.0f,1.0f),v=std::clamp(uv.y,0.0f,1.0f);
        const int x=std::clamp(static_cast<int>(std::floor(u*width())),0,width()-1);
        const int y=std::clamp(static_cast<int>(std::floor(v*height())),0,height()-1);
        Vec4 color{};
        for(unsigned sample=0;sample<sampleCount();++sample)color=color+storage->sampleColorAt(pixelIndex(x,y),sample);
        return color*(1.0f/static_cast<float>(sampleCount()));
    }

private:
    std::shared_ptr<Framebuffer> storage;
    ImageAspect imageAspect;
    ImageUsage imageUsage;

    std::size_t pixelIndex(int x,int y) const {
        if(x<0||x>=width()||y<0||y>=height())throw std::out_of_range("image coordinate is outside bounds");
        return static_cast<std::size_t>(y)*static_cast<std::size_t>(width())+static_cast<std::size_t>(x);
    }
    void requireAspect(ImageAspect expected) const {
        if(!storage||imageUsage==ImageUsage::None)throw std::invalid_argument("image needs framebuffer storage and usage flags");
        if(imageAspect!=expected)throw std::invalid_argument("image view has the wrong aspect");
    }
    void requireUsage(ImageUsage required) const {
        if(!hasUsage(imageUsage,required))throw std::invalid_argument("image usage does not permit this access");
    }
    void requireAnyUsage(ImageUsage allowed) const {
        if(!hasAnyUsage(imageUsage,allowed))throw std::invalid_argument("image usage does not permit this access");
    }
};

class Buffer {
public:
    Buffer(std::size_t byteSize,BufferUsage usage):storage(byteSize),bufferUsage(usage) { validate(); }
    Buffer(std::vector<std::byte> data,BufferUsage usage):storage(std::move(data)),bufferUsage(usage) { validate(); }

    std::size_t size() const noexcept { return storage.size(); }
    BufferUsage usage() const noexcept { return bufferUsage; }
    std::span<std::byte> bytes() noexcept { return storage; }
    std::span<const std::byte> bytes() const noexcept { return storage; }

    void write(std::size_t offset,std::span<const std::byte> source) {
        validateRange(offset,source.size());
        std::copy(source.begin(),source.end(),storage.begin()+static_cast<std::ptrdiff_t>(offset));
    }
    std::span<const std::byte> read(std::size_t offset,std::size_t length) const {
        validateRange(offset,length);
        return {storage.data()+offset,length};
    }
    void validate() const {
        if(storage.empty()||bufferUsage==BufferUsage::None)
            throw std::invalid_argument("buffer needs non-empty storage and at least one usage");
    }

private:
    std::vector<std::byte> storage;
    BufferUsage bufferUsage=BufferUsage::None;

    void validateRange(std::size_t offset,std::size_t length) const {
        if(offset>storage.size()||length>storage.size()-offset)
            throw std::out_of_range("buffer range is outside storage");
    }
};

class DescriptorSet {
public:
    void bindBuffer(std::string name,std::shared_ptr<Buffer> buffer,
                    std::size_t offset=0,std::size_t range=0) {
        if(name.empty()||!buffer)throw std::invalid_argument("buffer binding needs a name and resource");
        buffer->validate();
        if(offset>buffer->size())throw std::out_of_range("buffer binding offset is outside storage");
        if(range==0)range=buffer->size()-offset;
        if(range==0||range>buffer->size()-offset)throw std::out_of_range("buffer binding range is outside storage");
        bindings.insert_or_assign(std::move(name),BufferBinding{std::move(buffer),offset,range});
    }
    void bindTexture(std::string name,std::shared_ptr<const Texture> texture,SamplerState sampler={}) {
        if(name.empty()||!texture)throw std::invalid_argument("texture binding needs a name and resource");
        texture->validate();sampler.validate();
        bindings.insert_or_assign(std::move(name),TextureBinding{std::move(texture),sampler});
    }
    void bindImage(std::string name,std::shared_ptr<Image> image) {
        if(name.empty()||!image)throw std::invalid_argument("image binding needs a name and resource");
        image->validate();
        bindings.insert_or_assign(std::move(name),ImageBinding{std::move(image)});
    }
    std::span<const std::byte> buffer(const std::string& name) const {
        const auto& binding=std::get<BufferBinding>(require(name));
        return binding.resource->read(binding.offset,binding.range);
    }
    std::span<std::byte> writableBuffer(const std::string& name) const {
        const auto& binding=std::get<BufferBinding>(require(name));
        if(!hasUsage(binding.resource->usage(),BufferUsage::Storage))
            throw std::invalid_argument("writable buffer binding requires storage usage");
        return binding.resource->bytes().subspan(binding.offset,binding.range);
    }
    const Image& image(const std::string& name) const {
        return *std::get<ImageBinding>(require(name)).resource;
    }
    Image& writableImage(const std::string& name) const {
        const auto& resource=*std::get<ImageBinding>(require(name)).resource;
        if(!hasUsage(resource.usage(),ImageUsage::Storage))
            throw std::invalid_argument("writable image binding requires storage usage");
        return *std::get<ImageBinding>(require(name)).resource;
    }
    Color sampleTexture(const std::string& name,Vec2 uv,float lod=0,Vec2 uvDx={},Vec2 uvDy={}) const {
        const auto& binding=require(name);
        if(const auto* texture=std::get_if<TextureBinding>(&binding))
            return texture->resource->sample(uv,lod,uvDx,uvDy,texture->sampler);
        const Vec4 color=std::get<ImageBinding>(binding).resource->sampleColor(uv);
        return Color::fromFloat(color);
    }
    bool contains(const std::string& name) const { return bindings.find(name)!=bindings.end(); }
    void validate() const {
        for(const auto& [name,binding]:bindings) {
            if(name.empty())throw std::invalid_argument("descriptor name cannot be empty");
            if(const auto* buffer=std::get_if<BufferBinding>(&binding)) {
                buffer->resource->validate();
                if(buffer->range==0||buffer->offset>buffer->resource->size()||
                   buffer->range>buffer->resource->size()-buffer->offset)
                    throw std::invalid_argument("invalid descriptor buffer range");
            } else if(const auto* texture=std::get_if<TextureBinding>(&binding)) {
                texture->resource->validate();texture->sampler.validate();
            } else {
                std::get<ImageBinding>(binding).resource->validate();
            }
        }
    }

private:
    struct BufferBinding { std::shared_ptr<Buffer> resource;std::size_t offset=0,range=0; };
    struct TextureBinding { std::shared_ptr<const Texture> resource;SamplerState sampler; };
    struct ImageBinding { std::shared_ptr<Image> resource; };
    using Binding=std::variant<BufferBinding,TextureBinding,ImageBinding>;
    std::map<std::string,Binding> bindings;

    const Binding& require(const std::string& name) const {
        const auto found=bindings.find(name);
        if(found==bindings.end())throw std::out_of_range("descriptor binding not found: "+name);
        return found->second;
    }
};

} // namespace aethergl