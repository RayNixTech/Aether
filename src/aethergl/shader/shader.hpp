#pragma once

#include <aethergl/types.hpp>
#include <aethergl/render/resource_bindings.hpp>

#include <functional>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

namespace aethergl {

using ShaderUniform=std::variant<bool,int,float,Vec2,Vec3,Vec4,Mat4>;

struct ShaderVertexInput {
    Vec3 position{},normal{};
    Vec2 uv{};
    Vec4 color{1,1,1,1};
    Mat4 model=Mat4::identity(),view=Mat4::identity(),projection=Mat4::identity();
};

struct ShaderVertexOutput {
    Vec4 clipPosition{};
    Vec3 worldPosition{},normal{};
    Vec2 uv{};
    Vec4 color{1,1,1,1};
};

struct ShaderFragmentInput {
    Vec3 worldPosition{},normal{};
    Vec2 uv{};
    Vec4 color{1,1,1,1}; // Base color after material and base texture.
    Vec3 cameraPosition{};
    float depth=1.0f;
    const DescriptorSet* descriptors=nullptr;
    Vec2 uvDx{},uvDy{};
};

struct ShaderProgram {
    using Uniforms=std::map<std::string,ShaderUniform>;
    using VertexStage=std::function<ShaderVertexOutput(const ShaderVertexInput&,const Uniforms&)>;
    using FragmentStage=std::function<Vec4(const ShaderFragmentInput&,const Uniforms&)>;
    using FragmentDiscardStage=std::function<bool(Vec4,const ShaderFragmentInput&,const Uniforms&)>;

    std::string name;
    std::string aetherSource;
    bool threadSafe=false;
    Uniforms uniforms;
    std::shared_ptr<const DescriptorSet> descriptors;
    VertexStage vertex;
    FragmentStage fragment;
    FragmentDiscardStage discard;

    template<class T> void set(std::string key,T value) {
        uniforms.insert_or_assign(std::move(key),ShaderUniform{std::move(value)});
    }
    template<class T> const T& get(const std::string& key) const {
        const auto it=uniforms.find(key);
        if(it==uniforms.end())throw std::out_of_range("shader uniform not found: "+key);
        const auto* value=std::get_if<T>(&it->second);
        if(!value)throw std::invalid_argument("shader uniform has a different type: "+key);
        return *value;
    }
    void validate() const;
};

class AetherShaderCompiler {
public:
    static std::shared_ptr<ShaderProgram> compile(const std::string& source);
    static std::shared_ptr<ShaderProgram> load(const std::filesystem::path& path);
};

class ShaderSystem {
public:
    std::shared_ptr<ShaderProgram> create(std::string name,
                                          ShaderProgram::VertexStage vertex={},
                                          ShaderProgram::FragmentStage fragment={});
    std::shared_ptr<ShaderProgram> createFromSource(const std::string& source);
    std::shared_ptr<ShaderProgram> load(const std::filesystem::path& path);
    std::shared_ptr<ShaderProgram> find(const std::string& name) const;
    void erase(const std::string& name);
    void clear();
    std::size_t size() const { return programs.size(); }
private:
    std::map<std::string,std::shared_ptr<ShaderProgram>> programs;
};

} // namespace aethergl
