#include "resource_manager.hpp"

#include <filesystem>
#include <limits>
#include <stdexcept>
#include <utility>

namespace aethergl {
namespace {

std::size_t addBytes(std::size_t total,std::size_t amount) noexcept {
    return amount>std::numeric_limits<std::size_t>::max()-total?
        std::numeric_limits<std::size_t>::max():total+amount;
}

std::size_t arrayBytes(std::size_t count,std::size_t elementSize) noexcept {
    return count>std::numeric_limits<std::size_t>::max()/elementSize?
        std::numeric_limits<std::size_t>::max():count*elementSize;
}

std::size_t pathBytes(const std::filesystem::path& value) noexcept {
    using Character=std::filesystem::path::value_type;
    const auto capacity=value.native().capacity();
    return arrayBytes(capacity==std::numeric_limits<std::size_t>::max()?capacity:capacity+1,
                      sizeof(Character));
}

std::size_t textureBytes(const std::string& key,const Texture& texture) noexcept {
    std::size_t bytes=addBytes(sizeof(std::shared_ptr<Texture>)+sizeof(std::string),key.capacity()+1);
    bytes=addBytes(bytes,sizeof(Texture));
    bytes=addBytes(bytes,arrayBytes(texture.pixels.capacity(),sizeof(Color)));
    bytes=addBytes(bytes,arrayBytes(texture.mipmaps.capacity(),sizeof(std::vector<Color>)));
    for(const auto& mip: texture.mipmaps)
        bytes=addBytes(bytes,arrayBytes(mip.capacity(),sizeof(Color)));
    return bytes;
}

std::size_t materialBytes(const std::string& key,const Material& material) noexcept {
    std::size_t bytes=addBytes(sizeof(std::shared_ptr<Material>)+sizeof(std::string),key.capacity()+1);
    bytes=addBytes(bytes,sizeof(Material));
    bytes=addBytes(bytes,pathBytes(material.texturePath));
    if(material.texture)bytes=addBytes(bytes,textureBytes({},*material.texture));
    if(material.normalTexture)bytes=addBytes(bytes,textureBytes({},*material.normalTexture));
    if(material.emissionTexture)bytes=addBytes(bytes,textureBytes({},*material.emissionTexture));
    return bytes;
}

std::size_t meshBytes(const std::string& key,const Mesh& mesh) noexcept {
    std::size_t bytes=addBytes(sizeof(std::shared_ptr<Mesh>)+sizeof(std::string),key.capacity()+1);
    bytes=addBytes(bytes,sizeof(Mesh));
    bytes=addBytes(bytes,arrayBytes(mesh.positions.capacity(),sizeof(Vec3)));
    bytes=addBytes(bytes,arrayBytes(mesh.normals.capacity(),sizeof(Vec3)));
    bytes=addBytes(bytes,arrayBytes(mesh.uvs.capacity(),sizeof(Vec2)));
    bytes=addBytes(bytes,arrayBytes(mesh.colors.capacity(),sizeof(Vec4)));
    bytes=addBytes(bytes,arrayBytes(mesh.triangles.capacity(),sizeof(std::array<std::uint32_t,3>)));
    bytes=addBytes(bytes,arrayBytes(mesh.materialIds.capacity(),sizeof(std::string)));
    for(const auto& id:mesh.materialIds)bytes=addBytes(bytes,id.capacity()+1);
    for(const auto& [name,material]:mesh.materials) {
        bytes=addBytes(bytes,sizeof(std::pair<const std::string,Material>));
        bytes=addBytes(bytes,name.capacity()+1);
        bytes=addBytes(bytes,sizeof(Material));
        bytes=addBytes(bytes,pathBytes(material.texturePath));
        if(material.texture)bytes=addBytes(bytes,textureBytes({},*material.texture));
        if(material.normalTexture)bytes=addBytes(bytes,textureBytes({},*material.normalTexture));
        if(material.emissionTexture)bytes=addBytes(bytes,textureBytes({},*material.emissionTexture));
    }
    return bytes;
}

std::size_t totalBytes(const ResourceMemoryUsage& usage) noexcept {
    return addBytes(addBytes(usage.textures,usage.meshes),usage.materials);
}

}

ResourceManager::ResourceManager(std::shared_ptr<RenderDebug> debug):diagnostics(std::move(debug)){}

std::string ResourceManager::pathKey(const std::filesystem::path& path) {
    std::error_code error;
    auto normalized=std::filesystem::weakly_canonical(path,error);
    if(error)normalized=std::filesystem::absolute(path,error).lexically_normal();
    return normalized.generic_string();
}

std::shared_ptr<Texture> ResourceManager::loadTexture(const std::filesystem::path& path) {
    const std::string key=pathKey(path);
    {std::lock_guard lock(mutex);if(const auto it=textures.find(key);it!=textures.end())return it->second;}
    try {
        auto loaded=std::make_shared<Texture>(aethergl::loadTexture(path));
        std::lock_guard lock(mutex);
        if(const auto it=textures.find(key);it!=textures.end())return it->second;
        makeRoomLocked(textureBytes(key,*loaded),&key,ResourceType::Texture);
        return textures.emplace(key,std::move(loaded)).first->second;
    } catch(const std::exception& error) {
        if(diagnostics)diagnostics->error("assets",path.string()+": "+error.what());
        throw;
    }
}

std::shared_ptr<Mesh> ResourceManager::loadMesh(const std::filesystem::path& path) {
    const std::string key=pathKey(path);
    {std::lock_guard lock(mutex);if(const auto it=meshes.find(key);it!=meshes.end())return it->second;}
    try {
        auto loaded=std::make_shared<Mesh>(aethergl::loadOBJ(path));
        std::lock_guard lock(mutex);
        if(const auto it=meshes.find(key);it!=meshes.end())return it->second;
        makeRoomLocked(meshBytes(key,*loaded),&key,ResourceType::Mesh);
        return meshes.emplace(key,std::move(loaded)).first->second;
    } catch(const std::exception& error) {
        if(diagnostics)diagnostics->error("assets",path.string()+": "+error.what());
        throw;
    }
}

std::map<std::string,std::shared_ptr<Material>> ResourceManager::loadMaterials(const std::filesystem::path& path) {
    const std::string prefix=pathKey(path)+"#";
    try {
        auto loaded=aethergl::loadMTL(path);
        std::map<std::string,std::shared_ptr<Material>> result;
        std::lock_guard lock(mutex);
        std::vector<std::pair<std::string,std::shared_ptr<Material>>> pending;
        std::size_t incomingBytes=0;
        for(auto& [name,value]:loaded) {
            const std::string key=prefix+name;
            if(const auto it=materials.find(key);it!=materials.end()) {
                result.emplace(name,it->second);
                continue;
            }
            auto material=std::make_shared<Material>(std::move(value));
            const auto amount=materialBytes(key,*material);
            incomingBytes=addBytes(incomingBytes,amount);
            pending.emplace_back(key,material);
            result.emplace(name,std::move(material));
        }
        if(!pending.empty()) {
            makeRoomLocked(incomingBytes);
            try {
                for(const auto& [key,material]:pending)materials.emplace(key,material);
            } catch(...) {
                for(const auto& [key,material]:pending) {
                    const auto inserted=materials.find(key);
                    if(inserted!=materials.end()&&inserted->second==material)materials.erase(inserted);
                }
                throw;
            }
        }
        return result;
    } catch(const std::exception& error) {
        if(diagnostics)diagnostics->error("assets",path.string()+": "+error.what());
        throw;
    }
}

std::shared_ptr<Texture> ResourceManager::texture(const std::string& key) const {
    std::lock_guard lock(mutex);const auto it=textures.find(key);return it==textures.end()?nullptr:it->second;
}
std::shared_ptr<Mesh> ResourceManager::mesh(const std::string& key) const {
    std::lock_guard lock(mutex);const auto it=meshes.find(key);return it==meshes.end()?nullptr:it->second;
}
std::shared_ptr<Material> ResourceManager::material(const std::string& key) const {
    std::lock_guard lock(mutex);const auto it=materials.find(key);return it==materials.end()?nullptr:it->second;
}
void ResourceManager::store(std::string key,std::shared_ptr<Texture> value) {
    if(!value)throw std::invalid_argument("cannot store a null texture");value->validate();
    std::lock_guard lock(mutex);
    makeRoomLocked(textureBytes(key,*value),&key,ResourceType::Texture);
    textures.insert_or_assign(std::move(key),std::move(value));
}
void ResourceManager::store(std::string key,std::shared_ptr<Mesh> value) {
    if(!value)throw std::invalid_argument("cannot store a null mesh");value->validate();
    std::lock_guard lock(mutex);
    makeRoomLocked(meshBytes(key,*value),&key,ResourceType::Mesh);
    meshes.insert_or_assign(std::move(key),std::move(value));
}
void ResourceManager::store(std::string key,std::shared_ptr<Material> value) {
    if(!value)throw std::invalid_argument("cannot store a null material");value->validate();
    std::lock_guard lock(mutex);
    makeRoomLocked(materialBytes(key,*value),&key,ResourceType::Material);
    materials.insert_or_assign(std::move(key),std::move(value));
}
bool ResourceManager::erase(const std::string& key) {
    std::lock_guard lock(mutex);
    return textures.erase(key)+meshes.erase(key)+materials.erase(key)>0;
}
void ResourceManager::clear() {
    std::lock_guard lock(mutex);textures.clear();meshes.clear();materials.clear();
}
ResourceCounts ResourceManager::counts() const {
    std::lock_guard lock(mutex);return {textures.size(),meshes.size(),materials.size()};
}

ResourceMemoryUsage ResourceManager::memoryUsageLocked() const {
    ResourceMemoryUsage usage;
    for(const auto& [key,value]:textures)usage.textures=addBytes(usage.textures,textureBytes(key,*value));
    for(const auto& [key,value]:meshes)usage.meshes=addBytes(usage.meshes,meshBytes(key,*value));
    for(const auto& [key,value]:materials)usage.materials=addBytes(usage.materials,materialBytes(key,*value));
    usage.total=totalBytes(usage);
    return usage;
}

ResourceMemoryUsage ResourceManager::memoryUsage() const {
    std::lock_guard lock(mutex);return memoryUsageLocked();
}

std::size_t ResourceManager::memoryBudgetBytes() const {
    std::lock_guard lock(mutex);return maxMemoryBytes;
}

bool ResourceManager::evictOneUnusedLocked(const std::string* exceptKey,ResourceType exceptType) {
    for(auto it=textures.begin();it!=textures.end();++it)
        if((!exceptKey||exceptType!=ResourceType::Texture||it->first!=*exceptKey)&&it->second.use_count()==1) {
            textures.erase(it);return true;
        }
    for(auto it=meshes.begin();it!=meshes.end();++it)
        if((!exceptKey||exceptType!=ResourceType::Mesh||it->first!=*exceptKey)&&it->second.use_count()==1) {
            meshes.erase(it);return true;
        }
    for(auto it=materials.begin();it!=materials.end();++it)
        if((!exceptKey||exceptType!=ResourceType::Material||it->first!=*exceptKey)&&it->second.use_count()==1) {
            materials.erase(it);return true;
        }
    return false;
}

void ResourceManager::makeRoomLocked(std::size_t incomingBytes,const std::string* replacingKey,
                                     ResourceType replacingType) {
    if(!maxMemoryBytes)return;
    if(incomingBytes>maxMemoryBytes)
        throw std::length_error("resource exceeds the configured cache memory budget");
    const auto replacedBytes=[&]() -> std::size_t {
        if(!replacingKey)return 0;
        if(replacingType==ResourceType::Texture) {
            const auto it=textures.find(*replacingKey);
            return it==textures.end()?0:textureBytes(it->first,*it->second);
        }
        if(replacingType==ResourceType::Mesh) {
            const auto it=meshes.find(*replacingKey);
            return it==meshes.end()?0:meshBytes(it->first,*it->second);
        }
        const auto it=materials.find(*replacingKey);
        return it==materials.end()?0:materialBytes(it->first,*it->second);
    }();
    for(;;) {
        const std::size_t current=memoryUsageLocked().total;
        const std::size_t retained=current>=replacedBytes?current-replacedBytes:0;
        if(incomingBytes<=maxMemoryBytes&&retained<=maxMemoryBytes-incomingBytes)return;
        if(!evictOneUnusedLocked(replacingKey,replacingType))
            throw std::length_error("resource cache memory budget is exhausted by in-use resources");
    }
}

void ResourceManager::setMemoryBudgetBytes(std::size_t bytes) {
    std::lock_guard lock(mutex);
    const std::size_t previousBudget=maxMemoryBytes;
    maxMemoryBytes=bytes;
    while(bytes&&memoryUsageLocked().total>bytes) {
        if(!evictOneUnusedLocked()) {
            maxMemoryBytes=previousBudget;
            throw std::length_error("resource cache budget is below memory held by in-use resources");
        }
    }
}

ResourceCounts ResourceManager::evictUnused() {
    std::lock_guard lock(mutex);
    ResourceCounts evicted;
    bool removed=true;
    while(removed) {
        removed=false;
        for(auto it=meshes.begin();it!=meshes.end();)
            if(it->second.use_count()==1){it=meshes.erase(it);++evicted.meshes;removed=true;}else ++it;
        for(auto it=materials.begin();it!=materials.end();)
            if(it->second.use_count()==1){it=materials.erase(it);++evicted.materials;removed=true;}else ++it;
        for(auto it=textures.begin();it!=textures.end();)
            if(it->second.use_count()==1){it=textures.erase(it);++evicted.textures;removed=true;}else ++it;
    }
    return evicted;
}

} // namespace aethergl
