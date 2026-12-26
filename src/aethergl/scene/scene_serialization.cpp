#include "scene.hpp"

#include <iomanip>
#include <fstream>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace aethergl {
namespace {
constexpr std::uintmax_t maxSceneInputBytes=256ull*1024*1024;
constexpr std::size_t maxSceneItems=1'000'000;
constexpr std::size_t maxSceneNodes=100'000;
constexpr std::size_t maxSceneResources=100'000;
constexpr std::size_t maxSceneVertices=4'000'000;
constexpr std::size_t maxSceneFaces=4'000'000;
constexpr std::size_t maxSceneImageDimension=16'384;
constexpr std::size_t maxSceneImagePixels=16'000'000;

struct LoadBudget {
    std::size_t nodes=0,resources=0,vertices=0,faces=0;
    void add(std::size_t& current,std::size_t amount,std::size_t limit,const char* message) {
        if(current>limit||amount>limit-current)throw std::length_error(message);
        current+=amount;
    }
    void reserveNodes(std::size_t amount) {
        add(nodes,amount,maxSceneNodes,"scene node count exceeds the 100000 node limit");
    }
    void addResource() {
        add(resources,1,maxSceneResources,"scene resource count exceeds the 100000 resource limit");
    }
    void addVertices(std::size_t amount) {
        add(vertices,amount,maxSceneVertices,"scene mesh vertex count exceeds the 4000000 vertex limit");
    }
    void addFaces(std::size_t amount) {
        add(faces,amount,maxSceneFaces,"scene mesh face count exceeds the 4000000 face limit");
    }
};

void checkSceneInputSize(const std::filesystem::path& path) {
    std::error_code error;
    const auto size=std::filesystem::file_size(path,error);
    if(error)throw std::runtime_error("cannot determine scene file size: "+path.string());
    if(size>maxSceneInputBytes)throw std::length_error("scene file exceeds the 256 MiB input limit: "+path.string());
}

void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void validateTextureForSave(const std::shared_ptr<Texture>& texture){
    if(!texture)return;texture->validate();
    if(static_cast<int>(texture->filter)<0||static_cast<int>(texture->filter)>3||
       static_cast<int>(texture->addressU)<0||static_cast<int>(texture->addressU)>2||
       static_cast<int>(texture->addressV)<0||static_cast<int>(texture->addressV)>2||
       static_cast<int>(texture->colorSpace)<0||static_cast<int>(texture->colorSpace)>1)
        throw std::runtime_error("invalid scene texture settings");
}
void validateMaterialForSave(const Material& material){
    material.validate();const int mode=static_cast<int>(material.alphaMode);if(mode<0||mode>2)throw std::runtime_error("invalid scene alpha mode");
    validateTextureForSave(material.texture);validateTextureForSave(material.normalTexture);validateTextureForSave(material.emissionTexture);
}
void validateNodeForSave(const Node& node,std::size_t depth){
    if(depth>1024)throw std::runtime_error("scene graph nesting exceeds the supported limit");
    if(node.shader){node.shader->validate();if(node.shader->aetherSource.empty())throw std::runtime_error("scene serialization cannot save C++ shader callbacks; use an Aether .ashader program");const auto compiled=AetherShaderCompiler::compile(node.shader->aetherSource);for(const auto& [name,value]:node.shader->uniforms){const auto declared=compiled->uniforms.find(name);if(declared!=compiled->uniforms.end()&&declared->second.index()!=value.index())throw std::runtime_error("shader uniform type no longer matches its Aether source: "+name);}}
    if(node.mesh){node.mesh->validate();for(const auto& [name,material]:node.mesh->materials){(void)name;validateMaterialForSave(material);}}
    if(node.material)validateMaterialForSave(*node.material);
    for(const auto& child:node.children){if(!child)throw std::runtime_error("scene contains a null child");validateNodeForSave(*child,depth+1);}
}
std::size_t readCount(std::istream& in,std::size_t limit=maxSceneItems){std::size_t value=0;require(static_cast<bool>(in>>value),"invalid scene count");if(value>limit)throw std::length_error("scene count exceeds its supported limit");return value;}
void writeVec2(std::ostream& out,Vec2 v){out<<v.x<<' '<<v.y<<' ';}
void writeVec3(std::ostream& out,Vec3 v){out<<v.x<<' '<<v.y<<' '<<v.z<<' ';}
void writeVec4(std::ostream& out,Vec4 v){out<<v.x<<' '<<v.y<<' '<<v.z<<' '<<v.w<<' ';}
Vec2 readVec2(std::istream& in){Vec2 v;require(static_cast<bool>(in>>v.x>>v.y),"invalid scene vec2");return v;}
Vec3 readVec3(std::istream& in){Vec3 v;require(static_cast<bool>(in>>v.x>>v.y>>v.z),"invalid scene vec3");return v;}
Vec4 readVec4(std::istream& in){Vec4 v;require(static_cast<bool>(in>>v.x>>v.y>>v.z>>v.w),"invalid scene vec4");return v;}
void writeTexture(std::ostream& out,const std::shared_ptr<Texture>& texture){
    out<<static_cast<bool>(texture)<<' ';if(!texture)return;validateTextureForSave(texture);
    out<<texture->width<<' '<<texture->height<<' '<<static_cast<int>(texture->filter)<<' '
       <<static_cast<int>(texture->addressU)<<' '<<static_cast<int>(texture->addressV)<<' '
       <<static_cast<int>(texture->colorSpace)<<' '<<texture->maxAnisotropy<<' '<<texture->pixels.size()<<'\n';
    for(const auto& pixel:texture->pixels)out<<static_cast<unsigned>(pixel.r)<<' '<<static_cast<unsigned>(pixel.g)<<' '<<static_cast<unsigned>(pixel.b)<<' '<<static_cast<unsigned>(pixel.a)<<'\n';
}
std::shared_ptr<Texture> readTexture(std::istream& in,LoadBudget& budget){
    bool present=false;require(static_cast<bool>(in>>present),"invalid scene texture flag");if(!present)return{};
    budget.addResource();
    int width=0,height=0,filter=0,u=0,v=0,colorSpace=0,anisotropy=0;require(static_cast<bool>(in>>width>>height>>filter>>u>>v>>colorSpace>>anisotropy),"invalid scene texture header");
    if(width<=0||height<=0||filter<0||filter>3||u<0||u>2||v<0||v>2||colorSpace<0||colorSpace>1||anisotropy<1)throw std::runtime_error("scene texture settings are invalid");
    const auto w=static_cast<std::size_t>(width),h=static_cast<std::size_t>(height);
    if(w>maxSceneImageDimension||h>maxSceneImageDimension||w>std::numeric_limits<std::size_t>::max()/h||w*h>maxSceneImagePixels)
        throw std::length_error("scene texture dimensions exceed the supported image limit");
    const auto count=readCount(in,maxSceneImagePixels);if(w*h!=count)throw std::runtime_error("scene texture pixel count does not match dimensions");
    std::vector<Color> pixels;pixels.reserve(count);for(std::size_t i=0;i<count;++i){unsigned r=0,g=0,b=0,a=0;require(static_cast<bool>(in>>r>>g>>b>>a),"invalid scene texture pixel");if(r>255||g>255||b>255||a>255)throw std::runtime_error("scene texture channel out of range");pixels.push_back({static_cast<std::uint8_t>(r),static_cast<std::uint8_t>(g),static_cast<std::uint8_t>(b),static_cast<std::uint8_t>(a)});}
    auto texture=std::make_shared<Texture>(width,height,std::move(pixels));texture->filter=static_cast<Texture::Filter>(filter);texture->addressU=static_cast<Texture::AddressMode>(u);texture->addressV=static_cast<Texture::AddressMode>(v);texture->colorSpace=static_cast<Texture::ColorSpace>(colorSpace);texture->maxAnisotropy=anisotropy;return texture;
}
void writeMaterial(std::ostream& out,const Material& m){
    validateMaterialForSave(m);writeVec4(out,m.color);writeVec3(out,m.specular);writeVec3(out,m.emissive);
    out<<m.shininess<<' '<<m.ambient<<' '<<m.roughness<<' '<<m.metallic<<' '<<m.alphaCutoff<<' '<<static_cast<int>(m.alphaMode)<<' '<<std::quoted(m.texturePath.generic_string())<<'\n';
    writeTexture(out,m.texture);writeTexture(out,m.normalTexture);writeTexture(out,m.emissionTexture);
}
Material readMaterial(std::istream& in,LoadBudget& budget){
    Material m;int alpha=0;std::string texturePath;m.color=readVec4(in);m.specular=readVec3(in);m.emissive=readVec3(in);
    require(static_cast<bool>(in>>m.shininess>>m.ambient>>m.roughness>>m.metallic>>m.alphaCutoff>>alpha>>std::quoted(texturePath)),"invalid scene material");
    if(alpha<0||alpha>2)throw std::runtime_error("invalid scene alpha mode");m.alphaMode=static_cast<AlphaMode>(alpha);m.texturePath=std::filesystem::path(texturePath);
    m.texture=readTexture(in,budget);m.normalTexture=readTexture(in,budget);m.emissionTexture=readTexture(in,budget);m.validate();return m;
}
void writeUniform(std::ostream& out,const ShaderUniform& uniform){
    std::visit([&](const auto& value){using T=std::decay_t<decltype(value)>;
        if constexpr(std::is_same_v<T,bool>)out<<"bool "<<value<<'\n';
        else if constexpr(std::is_same_v<T,int>)out<<"int "<<value<<'\n';
        else if constexpr(std::is_same_v<T,float>)out<<"float "<<value<<'\n';
        else if constexpr(std::is_same_v<T,Vec2>)out<<"vec2 "<<value.x<<' '<<value.y<<'\n';
        else if constexpr(std::is_same_v<T,Vec3>)out<<"vec3 "<<value.x<<' '<<value.y<<' '<<value.z<<'\n';
        else if constexpr(std::is_same_v<T,Vec4>)out<<"vec4 "<<value.x<<' '<<value.y<<' '<<value.z<<' '<<value.w<<'\n';
        else if constexpr(std::is_same_v<T,Mat4>){out<<"mat4";for(float element:value.values)out<<' '<<element;out<<'\n';}
    },uniform);
}
ShaderUniform readUniform(std::istream& in){
    std::string type;require(static_cast<bool>(in>>type),"invalid saved shader uniform type");
    if(type=="bool"){int value=0;require(static_cast<bool>(in>>value)&&(value==0||value==1),"invalid saved bool uniform");return value!=0;}
    if(type=="int"){int value=0;require(static_cast<bool>(in>>value),"invalid saved int uniform");return value;}
    if(type=="float"){float value=0;require(static_cast<bool>(in>>value),"invalid saved float uniform");return value;}
    if(type=="vec2")return readVec2(in);
    if(type=="vec3")return readVec3(in);
    if(type=="vec4")return readVec4(in);
    if(type=="mat4"){Mat4 value;for(float& element:value.values)require(static_cast<bool>(in>>element),"invalid saved matrix uniform");return value;}
    throw std::runtime_error("unsupported saved shader uniform type: "+type);
}
void writeMesh(std::ostream& out,const Mesh& mesh){
    mesh.validate();out<<mesh.positions.size()<<'\n';for(auto v:mesh.positions)writeVec3(out,v);out<<'\n';
    out<<mesh.normals.size()<<'\n';for(auto v:mesh.normals)writeVec3(out,v);out<<'\n';
    out<<mesh.uvs.size()<<'\n';for(auto v:mesh.uvs)writeVec2(out,v);out<<'\n';
    out<<mesh.colors.size()<<'\n';for(auto v:mesh.colors)writeVec4(out,v);out<<'\n';
    out<<mesh.triangles.size()<<'\n';for(const auto& triangle:mesh.triangles)out<<triangle[0]<<' '<<triangle[1]<<' '<<triangle[2]<<'\n';
    out<<mesh.materialIds.size()<<'\n';for(const auto& id:mesh.materialIds)out<<std::quoted(id)<<'\n';
    out<<mesh.materials.size()<<'\n';for(const auto& [name,material]:mesh.materials){out<<std::quoted(name)<<'\n';writeMaterial(out,material);}
}
Mesh readMesh(std::istream& in,LoadBudget& budget){
    Mesh mesh;auto count=readCount(in,maxSceneVertices);budget.addVertices(count);mesh.positions.reserve(count);for(std::size_t i=0;i<count;++i)mesh.positions.push_back(readVec3(in));
    count=readCount(in,maxSceneVertices);mesh.normals.reserve(count);for(std::size_t i=0;i<count;++i)mesh.normals.push_back(readVec3(in));
    count=readCount(in,maxSceneVertices);mesh.uvs.reserve(count);for(std::size_t i=0;i<count;++i)mesh.uvs.push_back(readVec2(in));
    count=readCount(in,maxSceneVertices);mesh.colors.reserve(count);for(std::size_t i=0;i<count;++i)mesh.colors.push_back(readVec4(in));
    count=readCount(in,maxSceneFaces);budget.addFaces(count);mesh.triangles.reserve(count);for(std::size_t i=0;i<count;++i){std::array<std::uint32_t,3> t{};require(static_cast<bool>(in>>t[0]>>t[1]>>t[2]),"invalid scene triangle");mesh.triangles.push_back(t);}
    count=readCount(in,maxSceneFaces);mesh.materialIds.reserve(count);for(std::size_t i=0;i<count;++i){std::string id;require(static_cast<bool>(in>>std::quoted(id)),"invalid scene material id");mesh.materialIds.push_back(std::move(id));}
    count=readCount(in,maxSceneResources);for(std::size_t i=0;i<count;++i){budget.addResource();std::string name;require(static_cast<bool>(in>>std::quoted(name)),"invalid scene mesh material name");if(!mesh.materials.emplace(std::move(name),readMaterial(in,budget)).second)throw std::runtime_error("duplicate scene mesh material");}
    mesh.validate();return mesh;
}
void writeNode(std::ostream& out,const Node& node,std::size_t depth){
    if(depth>1024)throw std::runtime_error("scene graph nesting exceeds the supported limit");
    out<<"NODE "<<std::quoted(node.name)<<' ';writeVec3(out,node.position);writeVec3(out,node.rotation);writeVec3(out,node.scale);out<<'\n';
    out<<static_cast<bool>(node.mesh)<<'\n';if(node.mesh)writeMesh(out,*node.mesh);
    out<<static_cast<bool>(node.material)<<'\n';if(node.material)writeMaterial(out,*node.material);
    out<<static_cast<bool>(node.shader)<<'\n';if(node.shader){out<<std::quoted(node.shader->aetherSource)<<'\n'<<node.shader->uniforms.size()<<'\n';for(const auto& [name,value]:node.shader->uniforms){out<<std::quoted(name)<<' ';writeUniform(out,value);}}
    out<<node.children.size()<<'\n';for(const auto& child:node.children){if(!child)throw std::runtime_error("scene contains a null child");writeNode(out,*child,depth+1);}out<<"ENDNODE\n";
}
std::shared_ptr<Node> readNode(std::istream& in,std::size_t depth,int version,LoadBudget& budget){
    if(depth>1024)throw std::runtime_error("scene graph nesting exceeds the supported limit");
    std::string tag;require(static_cast<bool>(in>>tag)&&tag=="NODE","invalid scene node tag");auto node=std::make_shared<Node>();require(static_cast<bool>(in>>std::quoted(node->name)),"invalid scene node name");node->position=readVec3(in);node->rotation=readVec3(in);node->scale=readVec3(in);
    bool hasMesh=false,hasMaterial=false;require(static_cast<bool>(in>>hasMesh),"invalid scene mesh flag");if(hasMesh){budget.addResource();node->mesh=std::make_shared<Mesh>(readMesh(in,budget));}require(static_cast<bool>(in>>hasMaterial),"invalid scene material flag");if(hasMaterial){budget.addResource();node->material=readMaterial(in,budget);}
    if(version>=2){bool hasShader=false;require(static_cast<bool>(in>>hasShader),"invalid scene shader flag");if(hasShader){budget.addResource();std::string source;require(static_cast<bool>(in>>std::quoted(source)),"invalid saved Aether shader source");node->shader=AetherShaderCompiler::compile(source);const auto uniforms=readCount(in,maxSceneResources);for(std::size_t i=0;i<uniforms;++i){budget.addResource();std::string name;require(static_cast<bool>(in>>std::quoted(name)),"invalid saved shader uniform name");auto value=readUniform(in);const auto found=node->shader->uniforms.find(name);if(found==node->shader->uniforms.end())node->shader->uniforms.emplace(std::move(name),std::move(value));else{if(found->second.index()!=value.index())throw std::runtime_error("saved shader uniform does not match its Aether source: "+name);found->second=std::move(value);}}}}
    const auto children=readCount(in,maxSceneNodes);budget.reserveNodes(children);node->children.reserve(children);for(std::size_t i=0;i<children;++i)node->add(readNode(in,depth+1,version,budget));require(static_cast<bool>(in>>tag)&&tag=="ENDNODE","invalid scene node ending");return node;
}
}

void Scene::save(const std::filesystem::path& path)const{
    for(const auto& root:roots){if(!root)throw std::runtime_error("scene contains a null root node");validateNodeForSave(*root,0);}
    std::ofstream out(path,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("could not open scene file for writing: "+path.string());
    out<<"AETHER_SCENE 2\n"<<std::setprecision(std::numeric_limits<float>::max_digits10)<<roots.size()<<'\n';for(const auto& root:roots){if(!root)throw std::runtime_error("scene contains a null root node");writeNode(out,*root,0);}out.flush();if(!out)throw std::runtime_error("failed while writing scene file: "+path.string());
}
Scene Scene::load(const std::filesystem::path& path){
    std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("could not open scene file for reading: "+path.string());checkSceneInputSize(path);std::string magic;int version=0;require(static_cast<bool>(in>>magic>>version)&&magic=="AETHER_SCENE","invalid Aether scene file");if(version<1||version>2)throw std::runtime_error("unsupported Aether scene version: "+std::to_string(version));Scene scene;LoadBudget budget;const auto roots=readCount(in,maxSceneNodes);budget.reserveNodes(roots);scene.roots.reserve(roots);for(std::size_t i=0;i<roots;++i)scene.roots.push_back(readNode(in,0,version,budget));std::string trailing;if(in>>trailing)throw std::runtime_error("unexpected data after scene file");return scene;
}
}
