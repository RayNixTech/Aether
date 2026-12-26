#pragma once

#include "assets.hpp"
#include <aethergl/debug.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace aethergl {

struct ResourceCounts { std::size_t textures=0,meshes=0,materials=0; };
struct ResourceMemoryUsage {
    std::size_t textures=0,meshes=0,materials=0,total=0;
};

class ResourceManager {
public:
    explicit ResourceManager(std::shared_ptr<RenderDebug> debug={});

    std::shared_ptr<Texture> loadTexture(const std::filesystem::path& path);
    std::shared_ptr<Mesh> loadMesh(const std::filesystem::path& path);
    std::map<std::string,std::shared_ptr<Material>> loadMaterials(const std::filesystem::path& path);

    std::shared_ptr<Texture> texture(const std::string& key) const;
    std::shared_ptr<Mesh> mesh(const std::string& key) const;
    std::shared_ptr<Material> material(const std::string& key) const;
    void store(std::string key,std::shared_ptr<Texture> value);
    void store(std::string key,std::shared_ptr<Mesh> value);
    void store(std::string key,std::shared_ptr<Material> value);
    bool erase(const std::string& key);
    void clear();
    ResourceCounts counts() const;
    ResourceMemoryUsage memoryUsage() const;
    std::size_t memoryBudgetBytes() const;
    void setMemoryBudgetBytes(std::size_t bytes);
    ResourceCounts evictUnused();

private:
    enum class ResourceType { Texture, Mesh, Material };
    static std::string pathKey(const std::filesystem::path& path);
    ResourceMemoryUsage memoryUsageLocked() const;
    bool evictOneUnusedLocked(const std::string* exceptKey=nullptr,
                              ResourceType exceptType=ResourceType::Texture);
    void makeRoomLocked(std::size_t incomingBytes,const std::string* replacingKey=nullptr,
                        ResourceType replacingType=ResourceType::Texture);
    std::shared_ptr<RenderDebug> diagnostics;
    mutable std::mutex mutex;
    std::size_t maxMemoryBytes=0;
    std::unordered_map<std::string,std::shared_ptr<Texture>> textures;
    std::unordered_map<std::string,std::shared_ptr<Mesh>> meshes;
    std::unordered_map<std::string,std::shared_ptr<Material>> materials;
};

} // namespace aethergl
