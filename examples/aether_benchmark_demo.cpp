#include <aether/aether.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

int main() {
    using namespace aethergl;
    float renderScale=0.6f;
    Window window(WindowOptions{960,600,L"AetherGL - renderer stress demo",true,WindowMode::Windowed,renderScale,-1});
    window.center();
    RenderDevice device;
    auto target=device.createTarget("benchmark",window.renderWidth(),window.renderHeight());
    auto renderer=device.createRenderer("benchmark");
    renderer.pipeline.cullMode=CullMode::Back;
    Camera camera;camera.position={0,1.5f,11};camera.target={0,0,0};
    camera.resize(target->framebuffer->width,target->framebuffer->height);
    auto mesh=std::make_shared<Mesh>(Mesh::cube(0.82f));
    Material material;material.color={0.28f,0.63f,0.95f,1};material.roughness=0.36f;material.metallic=0.18f;
    auto sharedMaterial=std::make_shared<Material>(material);
    DirectionalLight sun;sun.direction=aether::normalized(Vec3{-0.3f,0.8f,0.5f});sun.intensity=1.8f;
    std::vector<DirectionalLight> lights{sun};
    UIContext ui(renderer);
    float objectCount=36;
    const unsigned maxWorkers=std::min(16u,std::max(1u,std::thread::hardware_concurrency()));
    float workerSetting=static_cast<float>(maxWorkers);
    bool wireframe=false;
    float fps=60;
    std::vector<float> renderTimesMs;
    renderTimesMs.reserve(120);
    RenderQueue queue;
    queue.reserve(160);
    auto previous=std::chrono::steady_clock::now();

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
        if(delta>0)fps=fps*0.88f+(1.0f/delta)*0.12f;

        const int count=static_cast<int>(objectCount);
        renderer.workerCount=static_cast<unsigned>(std::lround(workerSetting));
        const int columns=std::max(1,static_cast<int>(std::ceil(std::sqrt(static_cast<float>(count)))));
        std::vector<Mat4> transforms;transforms.reserve(static_cast<std::size_t>(count));
        for(int i=0;i<count;++i) {
            const int column=i%columns,row=i/columns;
            const float x=(column-(columns-1)*0.5f)*1.12f;
            const float y=(row-(columns-1)*0.5f)*0.95f;
            const float z=-static_cast<float>(row%3)*0.2f;
            const Mat4 model=aether::translation({x,y,z})*
                aether::rotationY(static_cast<float>(now.time_since_epoch().count()*1e-9)+i*0.13f)*
                aether::rotationX(i*0.07f);
            transforms.push_back(model);
        }
        queue.clear();
        queue.submitInstances(mesh,std::move(transforms),sharedMaterial,wireframe);

        renderer.diagnostics->resetStatistics();
        RenderPipeline pipeline;
        PipelinePass pass;pass.name="benchmark scene";pass.state=renderer.pipeline;
        pass.renderPass={true,true,{0.018f,0.025f,0.045f,1},1};
        pass.execute=[&](Renderer& active){queue.execute(active,camera,{},nullptr,{},lights);};
        const auto renderStart=std::chrono::steady_clock::now();
        pipeline.add(std::move(pass));
        pipeline.execute(renderer);
        renderer.resolve(1.0f,2.2f);
        const float renderMs=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-renderStart).count();
        renderTimesMs.push_back(renderMs);
        if(renderTimesMs.size()>120)renderTimesMs.erase(renderTimesMs.begin());
        auto sortedRenderTimes=renderTimesMs;
        std::sort(sortedRenderTimes.begin(),sortedRenderTimes.end());
        const float medianMs=sortedRenderTimes[sortedRenderTimes.size()/2];
        const float p95Ms=sortedRenderTimes[(sortedRenderTimes.size()-1)*95/100];
        const auto stats=renderer.diagnostics->statistics;

        ui.beginFrame(window.mousePosition(),window.mouseDown());
        ui.panel(15,15,272,350,"AETHERGL STRESS TEST");
        ui.label(27,49,"OBJECTS "+std::to_string(count),{220,231,247,255});
        ui.slider(27,64,244,objectCount,1,160);
        ui.label(27,88,"RENDER SCALE "+std::to_string(static_cast<int>(renderScale*100))+"%",{220,231,247,255});
        ui.slider(27,103,244,renderScale,0.35f,1.0f);
        window.setRenderScale(renderScale);
        ui.checkbox(27,129,"WIREFRAME",wireframe);
        ui.label(27,158,"FPS "+std::to_string(static_cast<int>(fps)),{220,231,247,255});
        ui.label(27,179,"CPU MED/P95 "+std::to_string(static_cast<int>(medianMs+0.5f))+"/"+
                 std::to_string(static_cast<int>(p95Ms+0.5f))+" ms",{190,205,225,255});
        ui.label(27,200,"DRAWS "+std::to_string(stats.drawCalls),{190,205,225,255});
        ui.label(27,221,"FRAGMENTS "+std::to_string(stats.rasterizedFragments),{190,205,225,255});
        ui.label(27,242,"DEPTH REJECTS "+std::to_string(stats.depthRejectedFragments),{190,205,225,255});
        ui.label(27,263,"CULLED "+std::to_string(stats.culledObjects),{190,205,225,255});
        ui.label(27,284,"WORKERS "+std::to_string(renderer.workerCount),{190,205,225,255});
        const auto framebufferMB=target->framebuffer->memoryUsageBytes()/(1024ull*1024ull);
        ui.label(27,305,"FRAMEBUFFER RAM "+std::to_string(framebufferMB)+" MB",{190,205,225,255});
        if(maxWorkers>1)ui.slider(27,320,244,workerSetting,1,static_cast<float>(maxWorkers));
        const std::string footer="CHANGE OBJECT COUNT TO MEASURE CPU RASTER LOAD";
        const Vec2 footerPosition=ui.anchoredPosition(15,12,static_cast<float>(footer.size()*4),7,UIAnchor::BottomLeft);
        ui.label(static_cast<int>(footerPosition.x),static_cast<int>(footerPosition.y),footer,{165,181,205,255},1);
        window.present(*target->framebuffer);
    }
    device.shutdown();
    return 0;
}
