#include <aether/aether.hpp>

#include <chrono>
#include <cmath>
#include <string>

int main() {
    using namespace aethergl;
    Window window(WindowOptions{960,600,L"AetherGL - 2D showcase",true,WindowMode::Windowed,1.0f,-1});
    window.center();
    RenderDevice device;
    auto target=device.createTarget("2d",window.renderWidth(),window.renderHeight());
    auto renderer=device.createRenderer("2d");
    UIContext ui(renderer);
    bool animate=true,showGrid=true;
    float speed=1.0f;
    double phase=0;
    using Clock=std::chrono::steady_clock;
    auto previous=Clock::now();
    float fps=60;

    while(window.poll()) {
        if(window.keyPressed(0x7A))window.toggleFullscreen();
        if(window.keyPressed(27))break;
        if(target->framebuffer->width!=window.renderWidth()||target->framebuffer->height!=window.renderHeight())
            target->resize(window.renderWidth(),window.renderHeight());
        ui.setViewport(target->framebuffer->width,target->framebuffer->height,window.width(),window.height());
        const auto now=Clock::now();
        const float delta=std::chrono::duration<float>(now-previous).count();
        previous=now;
        if(delta>0)fps=fps*0.9f+(1.0f/delta)*0.1f;
        if(animate)phase+=delta*speed;
        const int width=target->framebuffer->width,height=target->framebuffer->height;

        target->framebuffer->clear({9,13,24,255});
        if(showGrid) {
            for(int x=0;x<width;x+=40)renderer.line(x,0,x,height,{20,28,44,255});
            for(int y=0;y<height;y+=40)renderer.line(0,y,width,y,{20,28,44,255});
        }
        const int centerX=width*2/3,centerY=height/2;
        for(int i=0;i<32;++i) {
            const float angle=static_cast<float>(phase)+i*0.19634954f;
            const float orbit=55.0f+static_cast<float>(i%4)*19.0f;
            const int x=centerX+static_cast<int>(std::cos(angle)*orbit);
            const int y=centerY+static_cast<int>(std::sin(angle*1.35f)*orbit);
            const int radius=3+(i%5);
            const auto channel=static_cast<std::uint8_t>(110+(i*29)%130);
            renderer.circle(x,y,radius,{channel,static_cast<std::uint8_t>(210-channel/2),245,230});
        }
        for(int i=0;i<9;++i) {
            const int barHeight=30+static_cast<int>((std::sin(static_cast<float>(phase)*2+i*0.7f)+1)*65);
            const int x=width/2-170+i*38;
            renderer.rect(x,height-42-barHeight,25,barHeight,
                          {static_cast<std::uint8_t>(55+i*18),static_cast<std::uint8_t>(155+i*9),235,255});
        }
        renderer.line(width/2-190,height-42,width/2+185,height-42,{172,194,225,255},2);

        ui.beginFrame(window.mousePosition(),window.mouseDown());
        ui.panel(18,18,238,172,"AETHERGL 2D");
        ui.checkbox(29,51,"ANIMATE",animate);
        ui.checkbox(29,75,"GRID",showGrid);
        ui.label(29,103,"SPEED",{190,205,225,255});
        ui.slider(29,116,205,speed,0.1f,3.0f);
        ui.progressBar(29,144,205,8,(std::sin(static_cast<float>(phase))+1)*0.5f);
        ui.label(29,164,"FPS "+std::to_string(static_cast<int>(fps)),{220,231,247,255});
        const std::string footer="F11 FULLSCREEN  ESC EXIT";
        const Vec2 footerPosition=ui.anchoredPosition(18,12,static_cast<float>(footer.size()*4),7,UIAnchor::BottomLeft);
        ui.label(static_cast<int>(footerPosition.x),static_cast<int>(footerPosition.y),footer,{165,181,205,255},1);
        window.present(*target->framebuffer);
    }
    device.shutdown();
    return 0;
}
