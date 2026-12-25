#include <aether/aether.hpp>

#include <iostream>
#include <memory>

int main() {
    using namespace aethergl;
    RenderDevice device;
    auto mainTarget=device.createTarget("main",640,360);
    Renderer renderer=device.createRenderer("main");
    renderer.pipeline.cullMode=CullMode::Back;
    Camera camera;
    camera.position={0,0,4};
    camera.target={0,0,0};
    camera.resize(mainTarget->framebuffer->width,mainTarget->framebuffer->height);

    device.resources().store("cube",std::make_shared<Mesh>(Mesh::cube(1.7f)));
    auto node=std::make_shared<Node>();
    node->name="Aether cube";
    node->mesh=device.resources().mesh("cube");
    node->material=Material{{0.55f,0.75f,1.0f,1.0f},{0.8f,0.9f,1.0f},{0.01f,0.02f,0.05f},40,0.25f};
    Scene scene;
    scene.add(node);
    const std::vector<PointLight> lights{{{2,3,3},{1,0.85f,0.7f},1.3f,9}};
    RenderPipeline framePipeline;
    framePipeline.add({"scene",{true,true,{0.07f,0.086f,0.125f,1},1},renderer.pipeline,
        [&](Renderer& activeRenderer){scene.render(activeRenderer,camera,lights);}});
    framePipeline.execute(renderer);
    renderer.resolve(1.0f,2.2f);
    mainTarget->framebuffer->savePPM("aether_frame.ppm");

    using namespace aetherfl;
    World2D world;
    Body2D ball({1,3},1,0.25f),anchor({2,3},1,0.2f);
    anchor.fixed=true;
    world.add(ball);world.add(anchor);
    Spring2D spring(ball,anchor,1.0f,18.0f,1.2f);
    world.addSpring(spring);
    ball.applyTorque(0.1f);
    for(int i=0;i<60;++i)world.step(1.0f/60.0f,2);

    using namespace aetheral;
    auto sound=mix({tone(440,0.5f,"sine",44100,0.15f),tone(660,0.5f,"triangle",44100,0.1f)});
    sound=fade(sound,0.02f,0.08f);
    saveWav("aether_sound.wav",reverb(sound,0.5f,0.2f,0.25f));
    std::cout<<"Wrote aether_frame.ppm and aether_sound.wav; ball y="<<ball.position.y<<'\n';
    return 0;
}
