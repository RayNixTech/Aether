#include <aether/aether.hpp>
#include <aethergl/cpu.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
constexpr int SceneCount=6;
constexpr int PaletteSize=4;
constexpr int WarmupFrames=30;
constexpr int MeasureFrames=180;
constexpr int BenchmarkObjects=600;
const char* const SceneNames[SceneCount]={"GRID","WAVE","GALAXY","TUNNEL","SPHERE","CITY"};

struct Item { float x,y,z,rx,ry; int color; float distance; };
struct Result { float median=0,p95=0; };

// Fills the object list of one scene. t is the animation time in seconds.
void buildScene(int scene,int count,float t,std::vector<Item>& items) {
    items.clear();
    const int columns=std::max(1,static_cast<int>(std::ceil(std::sqrt(static_cast<float>(count)))));
    for(int i=0;i<count;++i) {
        const float f=static_cast<float>(i),u=(f+0.5f)/count;
        const int column=i%columns,row=i/columns;
        const float gx=column-(columns-1)*0.5f,gy=row-(columns-1)*0.5f;
        Item it{0,0,0,i*0.07f,t+i*0.13f,i%PaletteSize,0};
        switch(scene) {
        case 1: // wave on a floor
            it.x=gx;it.z=gy;it.y=std::sin(std::sqrt(gx*gx+gy*gy)*0.8f-t*3.0f)*0.9f-1.0f;
            it.rx=0;it.ry=0;break;
        case 2: { // three spiral arms
            const float radius=0.6f+std::sqrt(u)*8.0f;
            const float angle=radius*0.9f+(i%3)*2.0944f+t*0.25f;
            it.x=std::cos(angle)*radius;it.z=std::sin(angle)*radius;
            it.y=std::sin(f*12.9898f)*0.45f;break; }
        case 3: { // flying through a tunnel: heavy overdraw
            const float angle=(i%16)*0.3927f+(i/16)*0.12f;
            const float depth=std::fmod((i/16)*1.3f+t*4.0f,std::max(1,count/16+1)*1.3f);
            it.x=std::cos(angle)*4.0f;it.y=std::sin(angle)*4.0f;it.z=8.0f-depth;break; }
        case 4: { // evenly covered rotating sphere
            const float h=1.0f-2.0f*u,radius=std::sqrt(std::max(0.0f,1.0f-h*h));
            const float angle=f*2.39996f+t*0.35f;
            it.x=std::cos(angle)*radius*5.0f;it.y=h*5.0f;it.z=std::sin(angle)*radius*5.0f;break; }
        case 5: { // city: stacks of cubes
            const int side=std::max(1,static_cast<int>(std::ceil(std::sqrt(count/4.0f))));
            const int cell=i/4,level=i%4;
            const int height=1+(cell*7+cell/side*3)%4;
            it.x=(cell%side-(side-1)*0.5f)*1.5f;it.z=(cell/side-(side-1)*0.5f)*1.5f;
            it.y=std::min(level,height-1)*0.85f-2.0f; // surplus cubes hide inside the top one
            it.rx=0;it.ry=0;it.color=cell%PaletteSize;break; }
        default: // original grid
            it.x=gx*1.12f;it.y=gy*0.95f;it.z=-static_cast<float>(row%3)*0.2f;break;
        }
        items.push_back(it);
    }
}

float percentile(std::vector<float> values,int percent) {
    if(values.empty())return 0;
    const auto nth=values.begin()+static_cast<std::ptrdiff_t>((values.size()-1)*percent/100);
    std::nth_element(values.begin(),nth,values.end());
    return *nth;
}

std::string ms(float value) {
    const int tenths=static_cast<int>(value*10+0.5f);
    return std::to_string(tenths/10)+"."+std::to_string(tenths%10);
}
}

int main() {
    using namespace aethergl;
    float renderScale=0.6f,appliedScale=renderScale;
    Window window(WindowOptions{960,600,L"AetherGL - renderer stress demo",true,WindowMode::Windowed,renderScale,-1});
    window.center();
    RenderDevice device;
    auto target=device.createTarget("benchmark",window.renderWidth(),window.renderHeight());
    auto renderer=device.createRenderer("benchmark");
    renderer.pipeline.cullMode=CullMode::Back;
    Camera camera;camera.position={0,1.5f,11};camera.target={0,0,0};
    camera.resize(target->framebuffer->width,target->framebuffer->height);

    // Meshes and materials are created once and shared by all instances.
    auto mesh=std::make_shared<Mesh>(Mesh::cube(0.82f));
    std::array<std::shared_ptr<Material>,PaletteSize> materials;
    for(int i=0;i<PaletteSize;++i) {
        Material material;
        if(i==0)material.color={0.28f,0.63f,0.95f,1};
        if(i==1)material.color={0.95f,0.45f,0.30f,1};
        if(i==2)material.color={0.40f,0.85f,0.55f,1};
        if(i==3)material.color={0.90f,0.80f,0.35f,1};
        material.roughness=0.36f;material.metallic=0.18f;
        materials[i]=std::make_shared<Material>(material);
    }
    DirectionalLight sun;sun.direction=aether::normalized(Vec3{-0.3f,0.8f,0.5f});sun.intensity=1.8f;
    DirectionalLight fill=sun;fill.direction=aether::normalized(Vec3{0.8f,0.2f,0.3f});fill.intensity=0.7f;
    DirectionalLight rim=sun;rim.direction=aether::normalized(Vec3{0.1f,-0.4f,-0.9f});rim.intensity=0.9f;

    UIContext ui(renderer);
    float objectCount=36,sceneSetting=1,lightCount=1;
    const unsigned maxWorkers=std::min(16u,std::max(1u,std::thread::hardware_concurrency()));
    float workerSetting=static_cast<float>(maxWorkers);
    bool wireframe=false,paused=false,orbit=false,sortFront=true,simd=true,adaptive=false,showUi=true;
    float fps=60,animationTime=0,orbitAngle=0;

    std::vector<float> samples;samples.reserve(MeasureFrames);
    std::size_t sampleIndex=0;
    std::vector<Item> items;
    std::array<std::vector<Mat4>,PaletteSize> groups;
    std::vector<DirectionalLight> lights;
    RenderQueue queue;
    queue.reserve(PaletteSize);

    bool benchmarking=false,haveResults=false;
    int benchScene=0,benchFrame=0,savedScene=0;
    std::array<Result,SceneCount> results{};
    std::vector<float> benchSamples;benchSamples.reserve(MeasureFrames);
    std::string status="B: BENCHMARK  SPACE: PAUSE  H: HIDE UI  1-6: SCENE";
    auto previous=std::chrono::steady_clock::now();

    while(window.poll()) {
        if(window.keyPressed(0x7A))window.toggleFullscreen();
        if(window.keyPressed(27))break;
        if(window.keyPressed(' '))paused=!paused;
        if(window.keyPressed('H'))showUi=!showUi;
        if(!benchmarking) {
            for(int i=0;i<SceneCount;++i)if(window.keyPressed('1'+i))sceneSetting=static_cast<float>(i+1);
            if(window.keyPressed('B')) {
                benchmarking=true;haveResults=false;benchScene=0;benchFrame=0;benchSamples.clear();
                savedScene=static_cast<int>(std::lround(sceneSetting));
            }
        }
        if(target->framebuffer->width!=window.renderWidth()||target->framebuffer->height!=window.renderHeight()) {
            target->resize(window.renderWidth(),window.renderHeight());
            camera.resize(target->framebuffer->width,target->framebuffer->height);
        }
        const int fbWidth=target->framebuffer->width,fbHeight=target->framebuffer->height;
        ui.setViewport(fbWidth,fbHeight,window.width(),window.height());
        const auto now=std::chrono::steady_clock::now();
        const float delta=std::chrono::duration<float>(now-previous).count();previous=now;
        if(delta>0)fps=fps*0.88f+(1.0f/delta)*0.12f;
        if(!paused)animationTime+=std::min(delta,0.1f);
        if(orbit&&!paused)orbitAngle+=std::min(delta,0.1f)*0.3f;

        // The benchmark uses fixed time steps and a fixed camera so runs are comparable.
        const int scene=benchmarking?benchScene:std::clamp(static_cast<int>(std::lround(sceneSetting))-1,0,SceneCount-1);
        const int count=benchmarking?BenchmarkObjects:static_cast<int>(objectCount);
        const float t=benchmarking?benchFrame/60.0f:animationTime;
        static int lastScene=-1,lastCount=-1;
        if(scene!=lastScene||count!=lastCount) {samples.clear();sampleIndex=0;lastScene=scene;lastCount=count;}

        const float views[SceneCount][3]={{0,1.5f,11},{0,9,18},{0,9,14},{0,0,11},{0,2,14},{0,9,16}};
        // Pull back when a flat layout grows beyond the default view.
        const float zoom=(scene==0||scene==1||scene==5)?std::max(1.0f,std::sqrt(count/(scene==5?400.0f:160.0f))):1.0f;
        const float angle=benchmarking?0.0f:orbitAngle;
        camera.position={std::sin(angle)*views[scene][2]*zoom,views[scene][1]*zoom,std::cos(angle)*views[scene][2]*zoom};
        camera.target={0,0,0};

        renderer.workerCount=static_cast<unsigned>(std::lround(workerSetting));
        aether_cpu_set_simd_enabled(simd?1:0);

        buildScene(scene,count,t,items);
        if(sortFront) { // near objects first, so hidden fragments fail the depth test early
            const float cx=camera.position.x,cy=camera.position.y,cz=camera.position.z;
            for(Item& it:items)it.distance=(it.x-cx)*(it.x-cx)+(it.y-cy)*(it.y-cy)+(it.z-cz)*(it.z-cz);
            std::sort(items.begin(),items.end(),[](const Item& a,const Item& b){return a.distance<b.distance;});
        }
        for(auto& group:groups){group.clear();group.reserve(items.size()/PaletteSize+4);}
        for(const Item& it:items)
            groups[it.color].push_back(aether::translation({it.x,it.y,it.z})*
                aether::rotationY(it.ry)*aether::rotationX(it.rx));
        queue.clear();
        for(int i=0;i<PaletteSize;++i)
            if(!groups[i].empty())queue.submitInstances(mesh,std::move(groups[i]),materials[i],wireframe);

        const int activeLights=benchmarking?1:static_cast<int>(std::lround(lightCount));
        lights.assign({sun});
        if(activeLights>1)lights.push_back(fill);
        if(activeLights>2)lights.push_back(rim);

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

        if(samples.size()<120)samples.push_back(renderMs);
        else {samples[sampleIndex]=renderMs;sampleIndex=(sampleIndex+1)%samples.size();}
        const float medianMs=percentile(samples,50),p95Ms=percentile(samples,95);
        const auto stats=renderer.diagnostics->statistics;

        if(benchmarking) {
            if(benchFrame>=WarmupFrames)benchSamples.push_back(renderMs);
            status=std::string("BENCHMARK ")+SceneNames[benchScene]+" "+std::to_string(benchScene+1)+"/"+std::to_string(SceneCount);
            if(++benchFrame==WarmupFrames+MeasureFrames) {
                results[benchScene]={percentile(benchSamples,50),percentile(benchSamples,95)};
                benchSamples.clear();benchFrame=0;
                if(++benchScene==SceneCount) {
                    benchmarking=false;haveResults=true;sceneSetting=static_cast<float>(savedScene);
                    std::ofstream csv("aether_benchmark.csv");
                    csv<<"scene,objects,width,height,workers,simd,sorted,median_ms,p95_ms\n";
                    for(int i=0;i<SceneCount;++i)
                        csv<<SceneNames[i]<<','<<BenchmarkObjects<<','<<fbWidth<<','<<fbHeight<<','<<renderer.workerCount<<','
                           <<simd<<','<<sortFront<<','<<results[i].median<<','<<results[i].p95<<'\n';
                    csv.flush();
                    status=csv?"SAVED aether_benchmark.csv":"COULD NOT WRITE CSV";
                }
            }
        } else if(adaptive&&samples.size()>=30) {
            // Keep the render time near 16 ms by changing the resolution in small steps.
            if(medianMs>17.0f&&renderScale>0.5f) {renderScale=std::max(0.5f,renderScale-0.05f);samples.clear();sampleIndex=0;}
            else if(medianMs<11.0f&&renderScale<1.0f) {renderScale=std::min(1.0f,renderScale+0.05f);samples.clear();sampleIndex=0;}
        }

        const bool uiVisible=showUi&&!benchmarking;
        ui.beginFrame(window.mousePosition(),window.mouseDown()&&uiVisible);
        if(uiVisible) {
            ui.panel(10,10,210,278,"AETHERGL STRESS TEST");
            const std::string lines[]={
                std::string("SCENE ")+SceneNames[scene],
                "FPS "+std::to_string(static_cast<int>(fps)),
                "MED "+ms(medianMs)+" ms",
                "P95 "+ms(p95Ms)+" ms",
                "DRAWS "+std::to_string(stats.drawCalls),
                "FRAGS "+std::to_string(stats.rasterizedFragments),
                "REJECTS "+std::to_string(stats.depthRejectedFragments),
                "CULLED "+std::to_string(stats.culledObjects),
                "CORES "+std::to_string(aether_cpu_logical_core_count()),
                "FB RAM "+std::to_string(target->framebuffer->memoryUsageBytes()/(1024ull*1024ull))+" MB"};
            int y=40;
            for(const auto& line:lines){ui.label(22,y,line,{200,215,240,255});y+=20;}

            // UI coordinates are logical units, not framebuffer pixels.
            const int x=static_cast<int>(ui.logicalViewportSize().x)-220;
            ui.panel(x,10,210,318,"OPTIONS");
            ui.label(x+12,40,std::string("SCENE ")+std::to_string(scene+1),{220,231,247,255});
            ui.slider(x+12,54,184,sceneSetting,1,static_cast<float>(SceneCount));
            ui.label(x+12,74,"OBJECTS "+std::to_string(count),{220,231,247,255});
            ui.slider(x+12,88,184,objectCount,1,2000);
            ui.label(x+12,108,"SCALE "+std::to_string(static_cast<int>(renderScale*100+0.5f))+"%",{220,231,247,255});
            ui.slider(x+12,122,184,renderScale,0.35f,1.0f);
            ui.label(x+12,142,"LIGHTS "+std::to_string(activeLights),{220,231,247,255});
            ui.slider(x+12,156,184,lightCount,1,3);
            ui.label(x+12,176,"WORKERS "+std::to_string(renderer.workerCount),{220,231,247,255});
            if(maxWorkers>1)ui.slider(x+12,190,184,workerSetting,1,static_cast<float>(maxWorkers));
            ui.checkbox(x+12,210,"WIREFRAME",wireframe);
            ui.checkbox(x+12,229,"ORBIT CAMERA",orbit);
            ui.checkbox(x+12,248,"FRONT TO BACK",sortFront);
            ui.checkbox(x+12,267,"AVX2 SIMD",simd);
            ui.checkbox(x+12,286,"AUTO SCALE",adaptive);
            ui.checkbox(x+12,305,"PAUSE",paused);

            if(haveResults) {
                int row=static_cast<int>(ui.logicalViewportSize().y)-30-SceneCount*10;
                for(int i=0;i<SceneCount;++i,row+=10)
                    ui.label(230,row,std::string(SceneNames[i])+" "+ms(results[i].median)+" / "+ms(results[i].p95),{255,225,150,255},1);
            }
        }
        if(showUi||benchmarking) {
            const Vec2 position=ui.anchoredPosition(15,12,static_cast<float>(status.size()*4),7,UIAnchor::BottomLeft);
            ui.label(static_cast<int>(position.x),static_cast<int>(position.y),status,{165,181,205,255},1);
        }
        if(renderScale!=appliedScale) {window.setRenderScale(renderScale);appliedScale=renderScale;}
        window.present(*target->framebuffer);
    }
    device.shutdown();
    return 0;
}