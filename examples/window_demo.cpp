#include <aether/aether.hpp>

#include <memory>
#include <string>

int main() {
    using namespace aethergl;
    Framebuffer frame(800,450);
    Renderer renderer(frame);
    renderer.pipeline.cullMode=CullMode::Back;
    Window window(WindowOptions{800,450,L"AetherGL - CPU renderer",true,WindowMode::Windowed,1.0f,-1});
    window.center();
    Camera camera;camera.position={0,0,4};camera.resize(800,450);
    auto node=std::make_shared<Node>();node->mesh=std::make_shared<Mesh>(Mesh::cube(1.5f));
    node->material=Material{{0.35f,0.72f,1,1},{0.8f,0.9f,1},{0.01f,0.02f,0.05f},48,0.22f};
    Scene scene;scene.add(node);
    UIContext ui(renderer);
    bool rotating=true,wireframe=false;
    float rotationSpeed=0.012f;
    while(window.poll()) {
        if(window.keyPressed(0x7A))window.toggleFullscreen();
        if(frame.width!=window.renderWidth()||frame.height!=window.renderHeight()){
            frame.resize(window.renderWidth(),window.renderHeight());
            camera.resize(frame.width,frame.height);
        }
        ui.setViewport(frame.width,frame.height,window.width(),window.height());
        ui.beginFrame(window.mousePosition(),window.mouseDown());
        if(rotating){node->rotation.y+=rotationSpeed;node->rotation.x+=rotationSpeed*0.5f;}
        frame.clear({14,18,28,255});
        scene.render(renderer,camera,{{{2,3,3},{1,0.85f,0.7f},1.2f,10}},nullptr,wireframe);
        renderer.resolve(1.0f,2.2f);
        ui.label(14,14,"AETHERGL  CPU",{230,240,255,255},2);
        ui.panel(14,48,190,154,"SCENE CONTROL");
        ui.checkbox(24,78,"AUTO ROTATE",rotating);
        ui.checkbox(24,101,"WIREFRAME",wireframe);
        ui.label(24,126,"ROTATION SPEED",{180,196,219,255});
        ui.slider(24,139,164,rotationSpeed,0.0f,0.04f);
        ui.label(24,157,"RATE "+std::to_string(static_cast<int>(rotationSpeed*1000.0f)),{205,220,241,255});
        ui.progressBar(75,156,108,8,rotationSpeed/0.04f);
        if(ui.button(24,177,164,18,"RESET ROTATION"))node->rotation={};
        const std::string footer="F11 / ALT+ENTER: FULLSCREEN   ESC: EXIT";
        const Vec2 footerPosition=ui.anchoredPosition(14,12,static_cast<float>(footer.size()*4),7,UIAnchor::BottomLeft);
        ui.label(static_cast<int>(footerPosition.x),static_cast<int>(footerPosition.y),footer,{145,160,184,255});
        window.present(frame);
        if(window.keyDown(27))break;
    }
    return 0;
}
