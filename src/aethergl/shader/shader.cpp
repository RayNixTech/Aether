#include "shader.hpp"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace aethergl {
namespace {
enum class FragmentOpKind { BaseColor,Normal,UV,Depth,Constant,SampleTexture,Multiply,Add,Alpha };
struct FragmentOp { FragmentOpKind kind;std::string uniform; };

std::string trim(std::string value){
    const auto first=value.find_first_not_of(" \t\r\n");if(first==std::string::npos)return{};
    const auto last=value.find_last_not_of(" \t\r\n");return value.substr(first,last-first+1);
}
void noExtra(std::istringstream& line){std::string extra;if(line>>extra)throw std::invalid_argument("unexpected token in Aether shader: "+extra);}
float readFloat(std::istringstream& line){float value=0;if(!(line>>value)||!std::isfinite(value))throw std::invalid_argument("expected a finite float in Aether shader");return value;}
int readInt(std::istringstream& line){int value=0;if(!(line>>value))throw std::invalid_argument("expected an integer in Aether shader");return value;}
ShaderUniform readUniform(std::istringstream& line,const std::string& type){
    if(type=="bool"){std::string value;if(!(line>>value)||(value!="true"&&value!="false"&&value!="0"&&value!="1"))throw std::invalid_argument("expected bool uniform value");return value=="true"||value=="1";}
    if(type=="int")return readInt(line);
    if(type=="float")return readFloat(line);
    if(type=="vec2")return Vec2{readFloat(line),readFloat(line)};
    if(type=="vec3")return Vec3{readFloat(line),readFloat(line),readFloat(line)};
    if(type=="vec4")return Vec4{readFloat(line),readFloat(line),readFloat(line),readFloat(line)};
    if(type=="mat4"){Mat4 value;for(float& element:value.values)element=readFloat(line);return value;}
    throw std::invalid_argument("unsupported Aether shader uniform type: "+type);
}
bool componentOperation(const ShaderUniform& value,FragmentOpKind kind){
    if(std::holds_alternative<float>(value))return true;
    if(std::holds_alternative<Vec3>(value)||std::holds_alternative<Vec4>(value))return true;
    (void)kind;return false;
}
Vec4 multiplyColor(Vec4 color,const ShaderUniform& uniform){
    if(const auto* scalar=std::get_if<float>(&uniform))return color*(*scalar);
    if(const auto* v=std::get_if<Vec3>(&uniform))return {color.x*v->x,color.y*v->y,color.z*v->z,color.w};
    if(const auto* v=std::get_if<Vec4>(&uniform))return {color.x*v->x,color.y*v->y,color.z*v->z,color.w*v->w};
    throw std::invalid_argument("Aether shader multiply expects float, vec3, or vec4 uniform");
}
Vec4 addColor(Vec4 color,const ShaderUniform& uniform){
    if(const auto* scalar=std::get_if<float>(&uniform))return {color.x+*scalar,color.y+*scalar,color.z+*scalar,color.w+*scalar};
    if(const auto* v=std::get_if<Vec3>(&uniform))return {color.x+v->x,color.y+v->y,color.z+v->z,color.w};
    if(const auto* v=std::get_if<Vec4>(&uniform))return color+*v;
    throw std::invalid_argument("Aether shader add expects float, vec3, or vec4 uniform");
}
}

void ShaderProgram::validate() const {
    if(name.empty())throw std::invalid_argument("shader program name cannot be empty");
    if(!vertex&&!fragment)throw std::invalid_argument("shader program must provide a vertex or fragment stage");
    if(descriptors)descriptors->validate();
}

std::shared_ptr<ShaderProgram> AetherShaderCompiler::compile(const std::string& source){
    std::istringstream sourceStream(source);std::string text;int version=0;bool header=false,hasName=false,hasVertex=false,hasFragment=false;
    auto program=std::make_shared<ShaderProgram>();std::vector<FragmentOp> operations;std::vector<std::string> discardThresholds;
    while(std::getline(sourceStream,text)){
        text=trim(std::move(text));if(text.empty()||text[0]=='#'||text.rfind("//",0)==0)continue;
        std::istringstream line(text);std::string directive;if(!(line>>directive))continue;
        if(!header){if(directive!="AETHER_SHADER"||!(line>>version)||version!=1)throw std::invalid_argument("Aether shader must begin with 'AETHER_SHADER 1'");noExtra(line);header=true;continue;}
        if(directive=="name"){
            if(hasName||hasVertex)throw std::invalid_argument("Aether shader name must appear once before its stages");
            if(!(line>>std::quoted(program->name))||program->name.empty())throw std::invalid_argument("Aether shader needs a quoted non-empty name");noExtra(line);hasName=true;
        }else if(directive=="uniform"){
            if(hasVertex)throw std::invalid_argument("Aether shader uniforms must be declared before the vertex stage");
            std::string name,type;if(!(line>>name>>type)||name.empty())throw std::invalid_argument("uniform syntax is: uniform <name> <type> <default>");
            auto value=readUniform(line,type);noExtra(line);if(!program->uniforms.emplace(std::move(name),std::move(value)).second)throw std::invalid_argument("duplicate Aether shader uniform");
        }else if(directive=="vertex"){
            std::string mode;if(hasVertex||!hasName||!(line>>mode)||mode!="default")throw std::invalid_argument("Aether shader requires one 'vertex default' stage after its name");noExtra(line);hasVertex=true;
        }else if(directive=="fragment"){
            if(!hasVertex)throw std::invalid_argument("Aether fragment stage must follow 'vertex default'");
            std::string operation;if(!(line>>operation))throw std::invalid_argument("Aether fragment operation is missing");
            if(operation=="base_color"||operation=="normal"||operation=="uv"||operation=="depth"){
                noExtra(line);const auto kind=operation=="base_color"?FragmentOpKind::BaseColor:operation=="normal"?FragmentOpKind::Normal:operation=="uv"?FragmentOpKind::UV:FragmentOpKind::Depth;operations.push_back({kind,{}});
            }else if(operation=="sample"){
                std::string binding;if(!(line>>binding)||binding.empty())throw std::invalid_argument("Aether texture sample needs a binding name");
                noExtra(line);operations.push_back({FragmentOpKind::SampleTexture,std::move(binding)});
            }else if(operation=="discard"){
                std::string uniform;if(!(line>>uniform))throw std::invalid_argument("Aether discard needs a threshold uniform");
                noExtra(line);const auto found=program->uniforms.find(uniform);
                if(found==program->uniforms.end()||!std::holds_alternative<float>(found->second))
                    throw std::invalid_argument("Aether discard threshold must name a float uniform");
                discardThresholds.push_back(std::move(uniform));
            }else if(operation=="constant"||operation=="multiply"||operation=="add"||operation=="alpha"){
                std::string uniform;if(!(line>>uniform))throw std::invalid_argument("Aether fragment operation needs a uniform name");noExtra(line);
                const auto found=program->uniforms.find(uniform);if(found==program->uniforms.end())throw std::invalid_argument("unknown Aether shader uniform: "+uniform);
                const auto kind=operation=="constant"?FragmentOpKind::Constant:operation=="multiply"?FragmentOpKind::Multiply:operation=="add"?FragmentOpKind::Add:FragmentOpKind::Alpha;
                const bool valid=kind==FragmentOpKind::Alpha?std::holds_alternative<float>(found->second):kind==FragmentOpKind::Constant?(std::holds_alternative<Vec3>(found->second)||std::holds_alternative<Vec4>(found->second)):componentOperation(found->second,kind);
                if(!valid)throw std::invalid_argument("Aether fragment operation uses an incompatible uniform: "+uniform);
                operations.push_back({kind,std::move(uniform)});
            }else throw std::invalid_argument("unknown Aether fragment operation: "+operation);
            hasFragment=true;
        }else throw std::invalid_argument("unknown Aether shader directive: "+directive);
    }
    if(!header||!hasName||!hasVertex||!hasFragment)throw std::invalid_argument("incomplete Aether shader source");
    program->aetherSource=source;program->threadSafe=true;
    program->fragment=[operations=std::move(operations)](const ShaderFragmentInput& input,const ShaderProgram::Uniforms& uniforms){
        Vec4 color=input.color;
        for(const auto& operation:operations){
            switch(operation.kind){
            case FragmentOpKind::BaseColor:color=input.color;break;
            case FragmentOpKind::Normal:{const Vec3 normal=aether::normalized(input.normal);color={normal.x*0.5f+0.5f,normal.y*0.5f+0.5f,normal.z*0.5f+0.5f,1};break;}
            case FragmentOpKind::UV:color={input.uv.x,input.uv.y,0,1};break;
            case FragmentOpKind::Depth:color={input.depth,input.depth,input.depth,1};break;
            case FragmentOpKind::Constant:{const auto& value=uniforms.at(operation.uniform);if(const auto* v=std::get_if<Vec3>(&value))color={v->x,v->y,v->z,1};else color=std::get<Vec4>(value);break;}
            case FragmentOpKind::SampleTexture:{
                if(!input.descriptors)throw std::invalid_argument("Aether shader needs a descriptor set for texture sampling");
                color=input.descriptors->sampleTexture(operation.uniform,input.uv,0,input.uvDx,input.uvDy).toFloat();break;
            }
            case FragmentOpKind::Multiply:color=multiplyColor(color,uniforms.at(operation.uniform));break;
            case FragmentOpKind::Add:color=addColor(color,uniforms.at(operation.uniform));break;
            case FragmentOpKind::Alpha:color.w=std::get<float>(uniforms.at(operation.uniform));break;
            }
        }
        return color;
    };
    if(!discardThresholds.empty())program->discard=[thresholds=std::move(discardThresholds)](
        Vec4 color,const ShaderFragmentInput&,const ShaderProgram::Uniforms& uniforms) {
        for(const auto& name:thresholds)if(color.w<std::get<float>(uniforms.at(name)))return true;
        return false;
    };
    program->validate();return program;
}

std::shared_ptr<ShaderProgram> AetherShaderCompiler::load(const std::filesystem::path& path){
    std::ifstream input(path,std::ios::binary);if(!input)throw std::runtime_error("could not open Aether shader: "+path.string());
    std::string source((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());if(input.bad())throw std::runtime_error("failed while reading Aether shader: "+path.string());
    return compile(source);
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
std::shared_ptr<ShaderProgram> ShaderSystem::createFromSource(const std::string& source){
    auto program=AetherShaderCompiler::compile(source);const auto [it,inserted]=programs.emplace(program->name,program);
    if(!inserted)throw std::invalid_argument("shader program already exists: "+it->first);return program;
}
std::shared_ptr<ShaderProgram> ShaderSystem::load(const std::filesystem::path& path){
    auto program=AetherShaderCompiler::load(path);const auto [it,inserted]=programs.emplace(program->name,program);
    if(!inserted)throw std::invalid_argument("shader program already exists: "+it->first);return program;
}
std::shared_ptr<ShaderProgram> ShaderSystem::find(const std::string& name) const {
    const auto it=programs.find(name);return it==programs.end()?nullptr:it->second;
}
void ShaderSystem::erase(const std::string& name){programs.erase(name);}
void ShaderSystem::clear(){programs.clear();}

} // namespace aethergl
