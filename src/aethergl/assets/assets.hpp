#pragma once

#include <aethergl/types.hpp>

#include <filesystem>
#include <map>
#include <string>

namespace aethergl {

Mesh loadOBJ(const std::filesystem::path& path);
std::map<std::string,Material> loadMTL(const std::filesystem::path& path);
Texture loadTexture(const std::filesystem::path& path);

} // namespace aethergl
