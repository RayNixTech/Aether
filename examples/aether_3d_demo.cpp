#include <aether/aether.hpp>

#include <chrono>
#include <cmath>
#include <memory>
#include <string>

int main() {
    using namespace aethergl;
    Window window(WindowOptions{1000,640,L"AetherGL - 3D movement test",true,WindowMode::Windowed,1.0f,-1});
    window.center();
    RenderDevice device;
    auto target=device.createTarget("main",window.renderWidth(),window.renderHeight());
    auto renderer=device.createRenderer("main");
    Camera camera;camera.position={0,4.0f,7.0f};camera.target={0,0.8f,0};
    camera.resize(target->framebuffer->width,target->framebuffer->height);

    auto cube=device.resources().mesh("cube");
    if(!cube) {
        cube=std::make_shared<Mesh>(Mesh::cube(1.0f));
        device.resources().store("cube",cube);
    }
    auto makeNode=[&](Vec3 position,Vec3 scale,Vec3 color,float roughness,float metallic) {
        auto node=std::make_shared<Node>();
        node->mesh=cube;node->position=position;node->scale=scale;
        Material material;material.color={color.x,color.y,color.z,1};
        material.roughness=roughness;material.metallic=metallic;material.emissive=color*0.015f;
        node->material=material;
        return node;
    };
    Scene scene;
    auto player=makeNode({0,0.55f,0},{0.7f,1.1f,0.7f},{0.28f,0.68f,1.0f},0.35f,0.05f);
    scene.add(player);
    scene.add(makeNode({0,-0.15f,0},{18,0.3f,18},{0.12f,0.18f,0.22f},0.85f,0.0f));
    scene.add(makeNode({-4,0.55f,-3},{0.7f,1.1f,0.7f},{1.0f,0.32f,0.19f},0.72f,0.05f));
    scene.add(makeNode({4,0.55f,-3},{0.7f,1.1f,0.7f},{0.35f,1.0f,0.48f},0.42f,0.1f));
    scene.add(makeNode({-4,0.55f,3},{0.7f,1.1f,0.7f},{0.95f,0.72f,0.25f},0.38f,0.15f));
    scene.add(makeNode({4,0.55f,3},{0.7f,1.1f,0.7f},{0.75f,0.4f,0.95f},0.5f,0.1f));

    aethergl::InputMap input;
    input.bindAxis("move_x",0x41,0x44);
    input.bindAxis("move_z",0x53,0x57);
    input.bindKey("jump",0x20);
    input.bindKey("reset",0x52);
    input.bindKey("fullscreen",0x7A);
    input.bindKey("exit",27);
    aetherfl::World3D physics;
    physics.fixedTimeStep=1.0f/120.0f;
    aetherfl::Body3D playerBody({0,0.55f,0},1.0f);
    playerBody.radius=0.38f;
    playerBody.friction=0;
    physics.add(playerBody);

    DirectionalLight sun;sun.direction=aether::normalized(Vec3{-0.45f,0.8f,0.55f});sun.intensity=2.2f;
    sun.color={1.0f,0.88f,0.7f};
    std::vector<PointLight> pointLights{{{2.8f,4.1f,2.5f},{0.3f,0.55f,1.0f},3.0f,12.0f}};
    UIContext ui(renderer);
    auto previous=std::chrono::steady_clock::now();float fps=60;
    while(window.poll()) {
        if(input.pressed("fullscreen",window))window.toggleFullscreen();
        if(input.pressed("exit",window))break;
        if(target->framebuffer->width!=window.renderWidth()||target->framebuffer->height!=window.renderHeight()) {
            target->resize(window.renderWidth(),window.renderHeight());
            camera.resize(target->framebuffer->width,target->framebuffer->height);
        }
        ui.setViewport(target->framebuffer->width,target->framebuffer->height,window.width(),window.height());
        const auto now=std::chrono::steady_clock::now();
        const float delta=std::chrono::duration<float>(now-previous).count();previous=now;
        if(delta>0)fps=fps*0.9f+(1.0f/delta)*0.1f;

        if(input.pressed("reset",window)) {
            playerBody.position={0,0.55f,0};
            playerBody.velocity={};
            playerBody.grounded=false;
            playerBody.wake();
        }
        Vec3 move{input.axis("move_x",window),0,-input.axis("move_z",window)};
        const float moveLength=std::sqrt(move.x*move.x+move.z*move.z);
        if(moveLength>1.0f){move.x/=moveLength;move.z/=moveLength;}
        playerBody.velocity.x=move.x*5.0f;
        playerBody.velocity.z=move.z*5.0f;
        if(moveLength>0)playerBody.wake();
        if(input.pressed("jump",window)&&playerBody.grounded) {
            playerBody.velocity.y=6.2f;
            playerBody.grounded=false;
            playerBody.wake();
        }
        physics.advance(delta);
        player->position=playerBody.position;
        player->position.y+=player->scale.y*0.5f-playerBody.radius;
        camera.position={playerBody.position.x,playerBody.position.y+3.8f,playerBody.position.z+6.5f};
        camera.target={playerBody.position.x,playerBody.position.y+0.45f,playerBody.position.z};

        RenderPipeline pipeline;
        PipelinePass pass;pass.name="3d scene";pass.state=renderer.pipeline;
        pass.renderPass={true,true,{0.025f,0.035f,0.06f,1},1};
        pass.execute=[&](Renderer& active){scene.render(active,camera,pointLights,nullptr,false,{}, {sun});};
        pipeline.add(std::move(pass));
        pipeline.execute(renderer);
        renderer.resolve(1.0f,2.2f);

        ui.beginFrame(window.mousePosition(),window.mouseDown());
        ui.panel(16,16,230,145,"AETHER 3D PLAYGROUND");
        ui.label(27,48,"WASD  MOVE",{220,231,247,255});
        ui.label(27,66,"SPACE  JUMP",{220,231,247,255});
        ui.label(27,84,"R  RESET   F11  FULLSCREEN",{220,231,247,255});
        ui.label(27,108,playerBody.grounded?"STATE  GROUNDED":"STATE  AIRBORNE",
                 playerBody.grounded?Color{120,230,160,255}:Color{250,195,95,255});
        ui.label(27,132,"FPS "+std::to_string(static_cast<int>(fps)),{220,231,247,255});
        const std::string footer="AETHER INPUT  +  AETHER 3D RENDERER / PHYSICS";
        const Vec2 footerPosition=ui.anchoredPosition(16,12,static_cast<float>(footer.size()*4),7,UIAnchor::BottomLeft);
        ui.label(static_cast<int>(footerPosition.x),static_cast<int>(footerPosition.y),footer,{165,181,205,255},1);
        window.present(*target->framebuffer);
    }
    device.shutdown();
    return 0;
}
