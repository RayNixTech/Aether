#include "resource_manager.hpp"

#include <filesystem>
#include <stdexcept>
#include <utility>

namespace aethergl {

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
        for(auto& [name,value]:loaded) {
            const std::string key=prefix+name;
            auto [it,inserted]=materials.emplace(key,std::make_shared<Material>(std::move(value)));
            (void)inserted;result.emplace(name,it->second);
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
    std::lock_guard lock(mutex);textures.insert_or_assign(std::move(key),std::move(value));
}
void ResourceManager::store(std::string key,std::shared_ptr<Mesh> value) {
    if(!value)throw std::invalid_argument("cannot store a null mesh");value->validate();
    std::lock_guard lock(mutex);meshes.insert_or_assign(std::move(key),std::move(value));
}
void ResourceManager::store(std::string key,std::shared_ptr<Material> value) {
    if(!value)throw std::invalid_argument("cannot store a null material");value->validate();
    std::lock_guard lock(mutex);materials.insert_or_assign(std::move(key),std::move(value));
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

} // namespace aethergl
