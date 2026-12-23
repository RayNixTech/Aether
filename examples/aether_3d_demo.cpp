#include <aether/aether.hpp>

#include <chrono>
#include <memory>
#include <string>

int main() {
    using namespace aethergl;
    Window window(WindowOptions{1000,640,L"AetherGL - 3D materials and lights",true,WindowMode::Windowed,1.0f,-1});
    window.center();
    RenderDevice device;
    auto target=device.createTarget("main",window.renderWidth(),window.renderHeight());
    auto renderer=device.createRenderer("main");
    Camera camera;camera.position={0,1.6f,6.2f};camera.target={0,0,0};
    camera.resize(target->framebuffer->width,target->framebuffer->height);

    auto cube=device.resources().mesh("cube");
    if(!cube) {
        cube=std::make_shared<Mesh>(Mesh::cube(1.0f));
        device.resources().store("cube",cube);
    }
    auto makeNode=[&](Vec3 position,Vec3 color,float roughness,float metallic,float scale) {
        auto node=std::make_shared<Node>();
        node->mesh=cube;node->position=position;node->scale={scale,scale,scale};
        Material material;material.color={color.x,color.y,color.z,1};
        material.roughness=roughness;material.metallic=metallic;material.emissive=color*0.015f;
        node->material=material;
        return node;
    };
    Scene scene;
    auto hero=makeNode({0,0,0},{0.28f,0.68f,1.0f},0.24f,0.25f,1.65f);
    scene.add(hero);
    scene.add(makeNode({-2.15f,-0.5f,-0.8f},{1.0f,0.32f,0.19f},0.72f,0.05f,0.9f));
    scene.add(makeNode({2.15f,-0.5f,-0.8f},{0.35f,1.0f,0.48f},0.12f,0.8f,0.9f));
    scene.add(makeNode({0,1.65f,-1.2f},{0.95f,0.72f,0.25f},0.38f,0.55f,0.65f));

    DirectionalLight sun;sun.direction=aether::normalized(Vec3{-0.45f,0.8f,0.55f});sun.intensity=2.2f;
    sun.color={1.0f,0.88f,0.7f};
    std::vector<PointLight> pointLights{{{2.8f,2.1f,2.5f},{0.3f,0.55f,1.0f},3.0f,8.0f}};
    UIContext ui(renderer);
    bool rotate=true,wireframe=false,ao=true,backfaceCull=false;
    float roughness=hero->material->roughness,metallic=hero->material->metallic;
    auto previous=std::chrono::steady_clock::now();float fps=60;
    while(window.poll()) {
        if(window.keyPressed(0x7A))window.toggleFullscreen();
        if(window.keyPressed(27))break;
        if(target->framebuffer->width!=window.renderWidth()||target->framebuffer->height!=window.renderHeight()) {
            target->resize(window.renderWidth(),window.renderHeight());
            camera.resize(target->framebuffer->width,target->framebuffer->height);
        }
        ui.setViewport(target->framebuffer->width,target->framebuffer->height,window.width(),window.height());
        const auto now=std::chrono::steady_clock::now();
        const float delta=std::chrono::duration<float>(now-previous).count();previous=now;
        if(delta>0)fps=fps*0.9f+(1.0f/delta)*0.1f;
        if(rotate){hero->rotation.y+=delta*0.75f;hero->rotation.x+=delta*0.34f;}
        hero->material->roughness=roughness;hero->material->metallic=metallic;
        renderer.pipeline.cullMode=backfaceCull?CullMode::Back:CullMode::None;

        RenderPipeline pipeline;
        PipelinePass pass;pass.name="3d scene";pass.state=renderer.pipeline;
        pass.renderPass={true,true,{0.025f,0.035f,0.06f,1},1};
        pass.execute=[&](Renderer& active){scene.render(active,camera,pointLights,nullptr,wireframe,{}, {sun});};
        pipeline.add(std::move(pass));
        pipeline.execute(renderer);
        if(ao)renderer.ambientOcclusion(2,0.16f);
        renderer.resolve(1.0f,2.2f);

        ui.beginFrame(window.mousePosition(),window.mouseDown());
        ui.panel(16,16,228,237,"3D MATERIAL LAB");
        ui.checkbox(27,48,"AUTO ROTATE",rotate);
        ui.checkbox(27,72,"WIREFRAME",wireframe);
        ui.checkbox(27,96,"BACKFACE CULL",backfaceCull);
        ui.checkbox(27,120,"DEPTH AO",ao);
        ui.label(27,148,"ROUGHNESS",{190,205,225,255});
        ui.slider(27,162,200,roughness,0.04f,1.0f);
        ui.label(27,187,"METALLIC",{190,205,225,255});
        ui.slider(27,201,200,metallic,0.0f,1.0f);
        ui.label(27,226,"FPS "+std::to_string(static_cast<int>(fps)),{220,231,247,255});
        const std::string footer="PBR  POINT + DIRECTIONAL LIGHT  F11";
        const Vec2 footerPosition=ui.anchoredPosition(16,12,static_cast<float>(footer.size()*4),7,UIAnchor::BottomLeft);
        ui.label(static_cast<int>(footerPosition.x),static_cast<int>(footerPosition.y),footer,{165,181,205,255},1);
        window.present(*target->framebuffer);
    }
    device.shutdown();
    return 0;
}
