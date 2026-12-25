#include <aether/aether.hpp>

#include <algorithm>
#include <memory>
#include <string_view>

namespace {
class FrameCounter final:public aether::EngineSubsystem {
public:
    std::string_view name()const noexcept override{return "frame_counter";}
    void update(float,aether::EngineServices&)override{++frames;}
    unsigned long long frames=0;
};
}

int main(int argc,char** argv) {
    aether::EngineConfig config;
    config.graphics=true;
    config.physics2D=true;
    config.gravity2D={0,-9.81f};
    config.physicsFixedStep=1.0f/120.0f;
    config.graphicsOptions.defaultWorkerCount=0;

    aether::Engine engine(config);
    auto counter=std::make_unique<FrameCounter>();
    FrameCounter* frameCounter=counter.get();
    engine.addSubsystem(std::move(counter));
    if(argc>1)engine.loadPlugin(argv[1]);
    engine.initialize();

    auto target=engine.graphics()->createTarget("main",640,360);
    aethergl::RenderGraph graph;
    graph.createTransient("scene",640,360,aethergl::FramebufferMode::Compact);
    graph.importTarget("main",target);
    graph.addPass({"scene","scene",{}, {},{}, {},[](aethergl::RenderGraphContext& context) {
        context.renderer.rect(40,40,240,120,{36,92,148,255});
    }});
    graph.addPass({"composite","main",{"scene"},{},{},{},[](aethergl::RenderGraphContext& context) {
        const auto source=context.resource("scene")->framebuffer;
        auto& destination=context.renderer.framebuffer;
        if(destination.hasHDR()) {
            if(source->hasHDR())std::copy(source->hdrPixels.begin(),source->hdrPixels.end(),destination.hdrPixels.begin());
            else for(std::size_t i=0;i<source->pixels.size();++i)
                destination.hdrPixels[i]=source->pixels[i].toFloat();
        }
        std::copy(source->pixels.begin(),source->pixels.end(),destination.pixels.begin());
        std::copy(source->depth.begin(),source->depth.end(),destination.depth.begin());
    }});
    graph.execute(*engine.graphics());
    target->framebuffer->savePPM("aether_engine.ppm");

    for(int frame=0;frame<60;++frame)engine.update(1.0f/60.0f);
    engine.shutdown();
    return frameCounter->frames==60?0:1;
}
