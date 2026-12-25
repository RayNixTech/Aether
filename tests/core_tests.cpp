#include <aether/aether.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace aethergl;

void expect(bool condition,const std::string& message){if(!condition)throw std::runtime_error(message);}
void near(float actual,float expected,const std::string& message){if(std::abs(actual-expected)>1e-5f)throw std::runtime_error(message);}
template<class Fn>void throws(Fn&& fn,const std::string& message){try{fn();}catch(const std::exception&){return;}throw std::runtime_error(message);}
std::filesystem::path tempPath(const char* suffix){
    const auto tick=std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path()/(std::string("aether_test_")+std::to_string(tick)+suffix);
}

const std::string tintShader=R"(AETHER_SHADER 1
name "test_tint"
uniform tint vec4 0.5 2.0 1.0 0.25
uniform opacity float 0.7
vertex default
fragment base_color
fragment multiply tint
fragment alpha opacity
)";

void testAetherShaderCompiler(){
    auto shader=AetherShaderCompiler::compile(tintShader);
    expect(shader->name=="test_tint","shader name was not parsed");
    expect(shader->threadSafe,"compiled shader should be marked thread safe");
    const auto result=shader->fragment({{}, {}, {}, {0.4f,0.5f,0.6f,0.8f}, {}, 0.3f},shader->uniforms);
    near(result.x,0.2f,"shader red multiply failed");near(result.y,1.0f,"shader green multiply failed");
    near(result.z,0.6f,"shader blue multiply failed");near(result.w,0.7f,"shader alpha uniform failed");
    auto constant=AetherShaderCompiler::compile("AETHER_SHADER 1\nname \"constant\"\nuniform base vec3 0.1 0.2 0.3\nuniform glow vec3 0.2 0.1 0.0\nvertex default\nfragment constant base\nfragment add glow\n");
    const auto constantColor=constant->fragment({},constant->uniforms);near(constantColor.x,0.3f,"constant shader color failed");near(constantColor.y,0.3f,"shader add operation failed");
    throws([]{AetherShaderCompiler::compile("AETHER_SHADER 1\nname \"bad\"\nvertex default\nfragment divide missing\n");},"invalid shader operation should fail compilation");
    const auto shaderPath=tempPath(".ashader");{std::ofstream out(shaderPath);out<<tintShader;}
    auto loaded=AetherShaderCompiler::load(shaderPath);expect(loaded->name=="test_tint","shader file load failed");std::error_code ec;std::filesystem::remove(shaderPath,ec);
    ShaderSystem system;auto registered=system.createFromSource(tintShader);
    expect(system.find("test_tint")==registered,"shader system did not register source shader");
    throws([&]{system.createFromSource(tintShader);},"duplicate shader name should fail");
}

void testSceneRoundTrip(){
    Scene scene;auto root=std::make_shared<Node>();root->name="root node";root->position={2,3,4};
    root->mesh=std::make_shared<Mesh>(Mesh::cube(2));root->material=Material{};
    root->material->color={0.25f,0.5f,0.75f,1};
    root->material->texture=std::make_shared<Texture>(2,1,std::vector<Color>{{10,20,30,255},{40,50,60,255}});
    root->shader=AetherShaderCompiler::compile(tintShader);root->shader->set("tint",Vec4{0.25f,0.5f,0.75f,1});
    auto child=std::make_shared<Node>();child->name="child";child->position={-1,2,0};root->add(child);scene.add(root);
    const auto path=tempPath(".aether");scene.save(path);
    try{
        auto loaded=Scene::load(path);expect(loaded.roots.size()==1,"scene root count changed");
        const auto& restored=*loaded.roots.front();expect(restored.name==root->name,"node name changed");near(restored.position.x,2,"node transform changed");
        expect(restored.mesh&&restored.mesh->triangles.size()==12,"mesh did not round trip");
        expect(restored.material&&restored.material->texture&&restored.material->texture->pixels.size()==2,"material texture did not round trip");
        expect(restored.children.size()==1&&restored.children.front()->parent.lock().get()==&restored,"node hierarchy did not round trip");
        expect(restored.shader&&restored.shader->aetherSource==tintShader,"Aether shader source did not round trip");
        near(restored.shader->get<Vec4>("tint").x,0.25f,"shader uniform override did not round trip");
    }catch(...){std::error_code ec;std::filesystem::remove(path,ec);throw;}
    std::error_code ec;std::filesystem::remove(path,ec);

    Scene callbackScene;auto callbackNode=std::make_shared<Node>();
    callbackNode->shader=std::make_shared<ShaderProgram>();callbackNode->shader->name="cpp_callback";
    callbackNode->shader->fragment=[](const ShaderFragmentInput& input,const ShaderProgram::Uniforms&){return input.color;};
    callbackScene.add(callbackNode);throws([&]{callbackScene.save(tempPath(".aether"));},"C++ callback shader should not serialize");

    const auto legacy=tempPath(".aether");
    {std::ofstream out(legacy);out<<"AETHER_SCENE 1\n1\nNODE \"legacy\" 0 0 0 0 0 0 1 1 1\n0\n0\n0\nENDNODE\n";}
    auto oldScene=Scene::load(legacy);expect(oldScene.roots.size()==1&&oldScene.roots[0]->name=="legacy","version 1 scene compatibility failed");
    std::filesystem::remove(legacy,ec);
}

void testRaycasts(){
    aetherfl::World2D world;world.hasFloor=false;aetherfl::Body2D nearBody({2,0},1,0.5f),farBody({4,0},1,1);
    world.add(nearBody);world.add(farBody);const auto hits=world.raycastAll({0,0},{9,0},10);
    expect(hits.size()==2&&hits[0].body==&nearBody&&hits[1].body==&farBody,"2D raycast order failed");near(hits[0].distance,1.5f,"2D ray distance failed");near(hits[0].normal.x,-1,"2D ray normal failed");
    const auto ignored=world.raycast({0,0},{1,0},10,&nearBody);expect(ignored&&ignored->body==&farBody,"2D ignored-body raycast failed");
    const auto inside=world.raycast({2,0},{1,0},2,&farBody);expect(inside&&inside->body==&nearBody,"2D inside raycast failed");near(inside->distance,0.5f,"2D inside ray should report exit distance");
    throws([&]{world.raycast({0,0},{0,0},1);},"zero 2D ray direction should fail");

    aetherfl::World3D world3;world3.hasFloor=false;aetherfl::Body3D body3({0,0,3},1,1);world3.add(body3);
    const auto hit3=world3.raycast({0,0,0},{0,0,2},10);expect(hit3&&hit3->body==&body3,"3D raycast missed sphere");near(hit3->distance,2,"3D ray distance failed");near(hit3->normal.z,-1,"3D ray normal failed");
}

void testCollisionEvents(){
    aetherfl::World2D world;world.gravity={0,0};world.hasFloor=false;
    aetherfl::Body2D a({0,0},1,1),b({1,0},1,1);a.fixed=b.fixed=true;world.add(a);world.add(b);
    world.step(1.0f/60.0f);expect(world.collisionEvents.size()==1&&world.collisionEvents[0].phase==aetherfl::CollisionPhase::Enter,"2D enter event failed");
    world.step(1.0f/60.0f);expect(world.collisionEvents.size()==1&&world.collisionEvents[0].phase==aetherfl::CollisionPhase::Stay,"2D stay event failed");
    b.position={5,0};world.step(1.0f/60.0f);expect(world.collisionEvents.size()==1&&world.collisionEvents[0].phase==aetherfl::CollisionPhase::Exit,"2D exit event failed");

    aetherfl::World3D world3;world3.gravity={0,0,0};world3.hasFloor=false;
    aetherfl::Body3D c({0,0,0},1,1),d({1,0,0},1,1);c.fixed=d.fixed=true;world3.add(c);world3.add(d);
    world3.step(1.0f/60.0f);expect(world3.collisionEvents.size()==1&&world3.collisionEvents[0].phase==aetherfl::CollisionPhase::Enter,"3D enter event failed");
    d.position={5,0,0};world3.step(1.0f/60.0f);expect(world3.collisionEvents.size()==1&&world3.collisionEvents[0].phase==aetherfl::CollisionPhase::Exit,"3D exit event failed");
}

void testInputMapValidation(){
    aethergl::InputMap map;map.bindKey("jump",0x20);map.bindAxis("move_x",0x41,0x44);map.bindMouseButton("fire");
    aethergl::InputSnapshot snapshot;snapshot.keysDown[0x41]=true;snapshot.keysPressed[0x20]=true;snapshot.mouseDown[0]=true;snapshot.mouseReleased[0]=true;
    expect(map.down("move_x",snapshot),"mapped key-down action failed");near(map.axis("move_x",snapshot),-1,"negative action axis failed");
    expect(map.pressed("jump",snapshot),"mapped key-press edge failed");expect(map.down("fire",snapshot),"mapped mouse-down action failed");expect(map.released("fire",snapshot),"mapped mouse-release edge failed");
    snapshot.keysDown[0x44]=true;near(map.axis("move_x",snapshot),0,"opposite action keys should cancel");
    expect(map.unbind("jump"),"input action unbind failed");expect(!map.unbind("missing"),"missing action unbind should return false");
    throws([&]{map.bindKey("bad",256);},"out-of-range key should fail");
    throws([&]{map.bindAxis("bad",0x41,0x41);},"axis with duplicate keys should fail");
    throws([&]{map.bindMouseButton("bad",static_cast<aethergl::MouseButton>(4));},"invalid mouse button should fail");
    map.clear();
}

class MutatingSubsystem final:public aether::EngineSubsystem{
public:
    explicit MutatingSubsystem(aether::Engine& engine):engine(engine){}
    std::string_view name()const noexcept override{return "mutating_test";}
    void update(float,aether::EngineServices&)override{try{engine.removeSubsystem("mutating_test");}catch(const std::logic_error&){rejected=true;}}
    aether::Engine& engine;bool rejected=false;
};
class ShutdownSubsystem final:public aether::EngineSubsystem{
public:
    explicit ShutdownSubsystem(aether::Engine& engine):engine(engine){}
    std::string_view name()const noexcept override{return "shutdown_test";}
    void update(float,aether::EngineServices&)override{engine.shutdown();}
    aether::Engine& engine;
};
void testEngineLifecycle(){
    aether::EngineConfig config;config.graphics=false;config.hotReloadPlugins=false;
    aether::Engine engine(config);auto mutator=std::make_unique<MutatingSubsystem>(engine);auto* observed=mutator.get();engine.addSubsystem(std::move(mutator));
    engine.initialize();engine.update(1.0f/60.0f);expect(observed->rejected&&engine.initialized(),"engine accepted mutation during update");engine.shutdown();
    aether::Engine stopping(config);stopping.addSubsystem(std::make_unique<ShutdownSubsystem>(stopping));stopping.initialize();stopping.update(1.0f/60.0f);expect(!stopping.initialized(),"shutdown request was not deferred and completed");
}
}

int main(){
    const std::vector<std::pair<const char*,std::function<void()>>> tests{
        {"Aether shader compiler",testAetherShaderCompiler},
        {"scene serialization",testSceneRoundTrip},
        {"raycasts",testRaycasts},
        {"collision events",testCollisionEvents},
        {"input map validation",testInputMapValidation},
        {"engine lifecycle",testEngineLifecycle}
    };
    int failures=0;for(const auto& [name,test]:tests){try{test();std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& error){++failures;std::cerr<<"FAIL "<<name<<": "<<error.what()<<'\n';}catch(...){++failures;std::cerr<<"FAIL "<<name<<": unknown error\n";}}
    return failures?1:0;
}
