#include "shader.hpp"

#include <stdexcept>

namespace aethergl {

void ShaderProgram::validate() const {
    if(name.empty())throw std::invalid_argument("shader program name cannot be empty");
    if(!vertex&&!fragment)throw std::invalid_argument("shader program must provide a vertex or fragment stage");
}

std::shared_ptr<ShaderProgram> ShaderSystem::create(std::string name,
                                                    ShaderProgram::VertexStage vertex,
                                                    ShaderProgram::FragmentStage fragment) {
    auto program=std::make_shared<ShaderProgram>();
    program->name=std::move(name);program->vertex=std::move(vertex);program->fragment=std::move(fragment);
    program->validate();
    const auto [it,inserted]=programs.emplace(program->name,program);
    if(!inserted)throw std::invalid_argument("shader program already exists: "+it->first);
    return program;
}
std::shared_ptr<ShaderProgram> ShaderSystem::find(const std::string& name) const {
    const auto it=programs.find(name);return it==programs.end()?nullptr:it->second;
}
void ShaderSystem::erase(const std::string& name){programs.erase(name);}
void ShaderSystem::clear(){programs.clear();}

} // namespace aethergl
