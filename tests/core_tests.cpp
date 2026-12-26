#include <aether/aether.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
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

void testMemoryBudgetsAndCacheEviction(){
    const auto targetBytes=Framebuffer::estimateMemoryUsageBytes(1,1,FramebufferMode::HDR,1);
    RenderDeviceOptions options;options.maxTargetMemoryBytes=targetBytes;
    RenderDevice device(options);auto target=device.createTarget("budgeted",1,1);
    expect(device.targetMemoryUsageBytes()==target->framebuffer->memoryUsageBytes(),
           "render target memory accounting did not match its framebuffer");
    throws([&]{target->resize(2,2);},"render target resize exceeded the configured memory budget");
    expect(target->framebuffer->width==1&&target->framebuffer->height==1&&
           device.targetMemoryUsageBytes()==targetBytes,
           "failed render target resize changed dimensions or memory accounting");
    expect(device.destroyTarget("budgeted")&&device.targetMemoryUsageBytes()==0,
           "destroying a render target did not release its memory budget");

    ResourceManager resources;
    auto first=std::make_shared<Texture>(1,1,std::vector<Color>{{1,2,3,255}});
    resources.store("first",first);
    const auto oneTextureBytes=resources.memoryUsage().total;
    expect(oneTextureBytes>0,"resource cache did not account for texture memory");
    resources.setMemoryBudgetBytes(oneTextureBytes);
    first.reset();
    auto second=std::make_shared<Texture>(1,1,std::vector<Color>{{4,5,6,255}});
    resources.store("other",second);
    expect(!resources.texture("first")&&resources.texture("other")==second&&
           resources.memoryUsage().total<=oneTextureBytes,
           "resource cache did not evict an unused texture to honor its budget");
    throws([&]{resources.setMemoryBudgetBytes(1);},
           "resource cache accepted a budget below memory held by an in-use resource");
    expect(resources.memoryBudgetBytes()==oneTextureBytes&&resources.texture("other")==second,
           "failed resource budget change did not preserve the previous cache state");
    second.reset();
    const auto evicted=resources.evictUnused();
    expect(evicted.textures==1&&resources.counts().textures==0,
           "explicit resource cache eviction did not remove the unused texture");

    Framebuffer framebuffer(3,3,FramebufferMode::HDR);
    Renderer renderer(framebuffer);
    framebuffer.hdrPixels[4]={1,1,1,1};
    renderer.blur(1);
    expect(renderer.blurScratch.size()==9&&framebuffer.hdrPixels[4].x>0&&
           framebuffer.hdrPixels[4].x<1,
           "blur did not produce an output using its correctly sized scratch buffer");
    const auto scratchCapacity=renderer.blurScratch.capacity();
    renderer.blur(1);
    expect(renderer.blurScratch.capacity()==scratchCapacity,
           "blur did not reuse its scratch allocation");
    const auto center=framebuffer.hdrPixels[4].x;
    renderer.blur(0);
    near(framebuffer.hdrPixels[4].x,center,"zero-radius blur changed framebuffer contents");
    throws([&]{renderer.blur(-1);},"negative blur radius should fail");
}

void testGammaLookupAndResolve(){
    Framebuffer gammaFramebuffer(256,1,FramebufferMode::Compact);
    for(std::size_t i=0;i<gammaFramebuffer.pixels.size();++i) {
        const auto value=static_cast<std::uint8_t>(i);
        gammaFramebuffer.pixels[i]={value,static_cast<std::uint8_t>(255-value),
                                    static_cast<std::uint8_t>((i*73)%256),255};
    }
    Renderer gammaRenderer(gammaFramebuffer);
    gammaRenderer.gammaCorrect(2.2f);
    const auto expectedGamma=[](std::uint8_t value) {
        return static_cast<std::uint8_t>(std::lround(255*std::pow(value/255.0f,1.0f/2.2f)));
    };
    for(std::size_t i=0;i<gammaFramebuffer.pixels.size();++i) {
        const auto value=static_cast<std::uint8_t>(i);
        const Color color=gammaFramebuffer.pixels[i];
        expect(color.r==expectedGamma(value)&&color.g==expectedGamma(static_cast<std::uint8_t>(255-value))&&
               color.b==expectedGamma(static_cast<std::uint8_t>((i*73)%256)),
               "gamma lookup changed an output channel");
    }

    Framebuffer fusedFramebuffer(16,1),separateFramebuffer(16,1);
    for(std::size_t i=0;i<fusedFramebuffer.hdrPixels.size();++i) {
        const Vec4 color{static_cast<float>(i)*0.17f,static_cast<float>(15-i)*0.11f,
                         static_cast<float>(i%5)*0.43f,1};
        fusedFramebuffer.hdrPixels[i]=color;
        separateFramebuffer.hdrPixels[i]=color;
    }
    Renderer fusedRenderer(fusedFramebuffer),separateRenderer(separateFramebuffer);
    fusedRenderer.resolve(1.0f,2.2f);
    separateRenderer.toneMap(1.0f);
    separateRenderer.gammaCorrect(2.2f);
    for(std::size_t i=0;i<fusedFramebuffer.pixels.size();++i) {
        const Color fused=fusedFramebuffer.pixels[i],separate=separateFramebuffer.pixels[i];
        expect(fused.r==separate.r&&fused.g==separate.g&&fused.b==separate.b&&fused.a==separate.a,
               "fused resolve changed tone-mapped output");
    }
}

void testParallelResolveMatchesSerial(){
    Framebuffer serialFramebuffer(256,256),parallelFramebuffer(256,256);
    for(std::size_t i=0;i<serialFramebuffer.hdrPixels.size();++i) {
        const Vec4 color{static_cast<float>(i%257)/64.0f,static_cast<float>(i%113)/48.0f,
                         static_cast<float>(i%61)/32.0f,1};
        serialFramebuffer.hdrPixels[i]=color;
        parallelFramebuffer.hdrPixels[i]=color;
    }
    Renderer serialRenderer(serialFramebuffer),parallelRenderer(parallelFramebuffer);
    serialRenderer.workerCount=1;
    parallelRenderer.workerCount=4;
    serialRenderer.resolve(1.0f,2.2f);
    parallelRenderer.resolve(1.0f,2.2f);
    for(std::size_t i=0;i<serialFramebuffer.pixels.size();++i) {
        const Color serial=serialFramebuffer.pixels[i],parallel=parallelFramebuffer.pixels[i];
        expect(serial.r==parallel.r&&serial.g==parallel.g&&serial.b==parallel.b&&serial.a==parallel.a,
               "parallel resolve changed framebuffer output");
    }
}

void testParallelPostProcessingMatchesSerial(){
    Framebuffer serialFramebuffer(512,512,FramebufferMode::Compact);
    Framebuffer parallelFramebuffer(512,512,FramebufferMode::Compact);
    for(std::size_t i=0;i<serialFramebuffer.pixels.size();++i) {
        const Color color{static_cast<std::uint8_t>(i%251),
                          static_cast<std::uint8_t>((i*7)%241),
                          static_cast<std::uint8_t>((i*13)%239),255};
        const float depth=0.35f+static_cast<float>(i%41)*0.01f;
        serialFramebuffer.pixels[i]=parallelFramebuffer.pixels[i]=color;
        serialFramebuffer.depth[i]=parallelFramebuffer.depth[i]=depth;
    }
    Renderer serialRenderer(serialFramebuffer),parallelRenderer(parallelFramebuffer);
    serialRenderer.workerCount=1;
    parallelRenderer.workerCount=4;
    auto expectSamePixels=[&](const char* stage) {
        for(std::size_t i=0;i<serialFramebuffer.pixels.size();++i) {
            const Color serial=serialFramebuffer.pixels[i],parallel=parallelFramebuffer.pixels[i];
            expect(serial.r==parallel.r&&serial.g==parallel.g&&serial.b==parallel.b&&serial.a==parallel.a,
                   std::string("parallel ")+stage+" changed framebuffer output");
        }
    };

    serialRenderer.toneMap(1.3f);parallelRenderer.toneMap(1.3f);
    expectSamePixels("tone mapping");
    serialRenderer.gammaCorrect(2.2f);parallelRenderer.gammaCorrect(2.2f);
    expectSamePixels("gamma correction");
    serialRenderer.blur(2);parallelRenderer.blur(2);
    expectSamePixels("blur");
    const auto beforeAmbientOcclusion=serialFramebuffer.pixels;
    serialRenderer.ambientOcclusion(4,0.65f,0.003f);
    parallelRenderer.ambientOcclusion(4,0.65f,0.003f);
    expectSamePixels("ambient occlusion");
    bool ambientOcclusionChanged=false;
    for(std::size_t i=0;i<serialFramebuffer.pixels.size();++i) {
        const Color before=beforeAmbientOcclusion[i],after=serialFramebuffer.pixels[i];
        if(before.r!=after.r||before.g!=after.g||before.b!=after.b) {
            ambientOcclusionChanged=true;
            break;
        }
    }
    expect(ambientOcclusionChanged,"ambient occlusion test did not produce a visible change");
}

void testAetherShaderCompiler(){
    auto shader=AetherShaderCompiler::compile(tintShader);
    expect(shader->name=="test_tint","shader name was not parsed");
    expect(shader->threadSafe,"compiled shader should be marked thread safe");
    const auto result=shader->fragment({{}, {}, {}, {0.4f,0.5f,0.6f,0.8f}, {}, 0.3f},shader->uniforms);
    near(result.x,0.2f,"shader red multiply failed");near(result.y,1.0f,"shader green multiply failed");
    near(result.z,0.6f,"shader blue multiply failed");near(result.w,0.7f,"shader alpha uniform failed");
    auto constant=AetherShaderCompiler::compile("AETHER_SHADER 1\nname \"constant\"\nuniform base vec3 0.1 0.2 0.3\nuniform glow vec3 0.2 0.1 0.0\nvertex default\nfragment constant base\nfragment add glow\n");
    const auto constantColor=constant->fragment({},constant->uniforms);near(constantColor.x,0.3f,"constant shader color failed");near(constantColor.y,0.3f,"shader add operation failed");
        auto masked=AetherShaderCompiler::compile("AETHER_SHADER 1\nname \"masked\"\nuniform cutoff float 0.5\nvertex default\nfragment base_color\nfragment discard cutoff\n");
        ShaderFragmentInput maskedInput;maskedInput.color.w=0.25f;
        expect(masked->discard&&masked->discard(maskedInput.color,maskedInput,masked->uniforms),
            "Aether shader discard threshold failed");
        maskedInput.color.w=0.75f;
        expect(!masked->discard(maskedInput.color,maskedInput,masked->uniforms),
            "Aether shader discarded a fragment above its threshold");
    throws([]{AetherShaderCompiler::compile("AETHER_SHADER 1\nname \"bad\"\nvertex default\nfragment divide missing\n");},"invalid shader operation should fail compilation");
    const auto shaderPath=tempPath(".ashader");{std::ofstream out(shaderPath);out<<tintShader;}
    auto loaded=AetherShaderCompiler::load(shaderPath);expect(loaded->name=="test_tint","shader file load failed");std::error_code ec;std::filesystem::remove(shaderPath,ec);
    ShaderSystem system;auto registered=system.createFromSource(tintShader);
    expect(system.find("test_tint")==registered,"shader system did not register source shader");
    throws([&]{system.createFromSource(tintShader);},"duplicate shader name should fail");
}

    void testMultisampleFramebuffer(){
        Framebuffer framebuffer(1,1,FramebufferMode::HDR,4);
        expect(framebuffer.sampleCount==4&&framebuffer.multisampleHDRPixels.size()==4,
            "multisample framebuffer storage was not allocated");
        framebuffer.clearHDR({0,0,0,1},1);
        framebuffer.multisampleHDRPixels={{1,0,0,1},{0,1,0,1},{0,0,1,1},{1,1,1,1}};
        framebuffer.multisampleDepth={0.8f,0.6f,0.4f,0.2f};
        framebuffer.resolveSamples();
        near(framebuffer.hdrPixels[0].x,0.5f,"multisample red resolve failed");
        near(framebuffer.hdrPixels[0].y,0.5f,"multisample green resolve failed");
        near(framebuffer.hdrPixels[0].z,0.5f,"multisample blue resolve failed");
        near(framebuffer.depth[0],0.2f,"multisample depth resolve failed");
        framebuffer.resize(2,2);
        expect(framebuffer.sampleCount==4&&framebuffer.multisampleHDRPixels.size()==16,
            "framebuffer resize lost multisample storage");
        framebuffer.validate();
        throws([]{Framebuffer invalid(1,1,FramebufferMode::HDR,3);},
            "unsupported framebuffer sample count should fail");
    }

    void testMultisampleRasterCoverage(){
        Framebuffer framebuffer(8,8,FramebufferMode::HDR,4);
        Renderer renderer(framebuffer);
        Mesh triangle;
        triangle.positions={{-0.75f,-0.75f,0},{0.75f,-0.75f,0},{0,0.75f,0}};
        triangle.triangles={{{0,1,2}}};
        renderer.drawMesh(triangle);
        framebuffer.resolveSamples();
        const float edgePixel=framebuffer.hdrPixels[6*8+1].x;
        expect(edgePixel>0.05f&&edgePixel<0.15f,
               "multisample rasterizer did not produce fractional edge coverage");
    }

    void testStencilOperations(){
        Framebuffer framebuffer(8,8,FramebufferMode::HDR);
        Renderer renderer(framebuffer);
        renderer.pipeline.stencilTest=true;
        renderer.pipeline.stencilPass=StencilOp::Replace;
        renderer.pipeline.stencilReference=7;
        Mesh triangle;
        triangle.positions={{-0.75f,-0.75f,0},{0.75f,-0.75f,0},{0,0.75f,0}};
        triangle.triangles={{{0,1,2}}};
        renderer.drawMesh(triangle);
        expect(framebuffer.stencilAt(4*8+4,0)==7,"stencil replace operation failed");
        renderer.pipeline.stencilCompare=StencilCompare::Never;
        renderer.pipeline.stencilFail=StencilOp::Zero;
        renderer.drawMesh(triangle);
        expect(framebuffer.stencilAt(4*8+4,0)==0,"stencil fail operation failed");
    }

    void testDescriptorResources(){
        auto buffer=std::make_shared<Buffer>(4,BufferUsage::Storage|BufferUsage::Uniform);
        buffer->bytes()[1]=std::byte{0x2a};buffer->bytes()[2]=std::byte{0x7f};
        auto texture=std::make_shared<Texture>(1,1,std::vector<Color>{{64,128,192,255}});
        SamplerState sampler;sampler.filter=Texture::Filter::Nearest;
        sampler.addressU=Texture::AddressMode::Clamp;sampler.addressV=Texture::AddressMode::Clamp;
        auto descriptors=std::make_shared<DescriptorSet>();
        descriptors->bindBuffer("constants",buffer,1,2);
        descriptors->bindTexture("albedo",texture,sampler);
        const auto bytes=descriptors->buffer("constants");
        expect(bytes.size()==2&&bytes[0]==std::byte{0x2a}&&bytes[1]==std::byte{0x7f},
               "descriptor buffer range failed");
        descriptors->writableBuffer("constants")[0]=std::byte{0x11};
        expect(buffer->bytes()[1]==std::byte{0x11},"writable storage descriptor failed");
        const auto shader=AetherShaderCompiler::compile(
            "AETHER_SHADER 1\nname \"sample_test\"\nvertex default\nfragment sample albedo\n");
        auto boundShader=std::make_shared<ShaderProgram>(*shader);
        boundShader->descriptors=descriptors;
        ShaderFragmentInput input;input.uv={0.5f,0.5f};input.descriptors=descriptors.get();
        const Vec4 sampled=boundShader->fragment(input,boundShader->uniforms);
        near(sampled.x,64.0f/255.0f,"Aether shader descriptor texture sample failed");
        throws([&]{descriptors->buffer("missing");},"missing descriptor should fail");

        RenderDeviceOptions options;options.sampleCount=2;
        RenderDevice device(options);auto target=device.createTarget("image_target",1,1);
        expect(target->colorImage->format()==ImageFormat::Rgba32Float&&target->colorImage->sampleCount()==2,
               "render-target color image metadata failed");
        DescriptorSet imageDescriptors;imageDescriptors.bindImage("target",target->colorImage);
        imageDescriptors.writableImage("target").writeColor(0,0,{0.5f,0,0,1},1);
        const Vec4 imageSample=imageDescriptors.sampleTexture("target",{0.5f,0.5f}).toFloat();
        near(imageSample.x,64.0f/255.0f,"multisample image descriptor resolve failed");
        target->depthImage->writeDepth(0,0,0.25f,0);
        near(target->depthImage->readDepth(0,0,0),0.25f,"depth image view access failed");
        target->stencilImage->writeStencil(0,0,9,1);
        expect(target->stencilImage->readStencil(0,0,1)==9,"stencil image view access failed");
    }

    void testCommandBuffer(){
        Framebuffer framebuffer(64,64,FramebufferMode::HDR,4);
        Renderer renderer(framebuffer);
        PipelineState original;original.depthTest=false;renderer.pipeline=original;
        Camera camera;camera.position={0,0,5};camera.target={0,0,0};camera.resize(64,64);
        auto triangle=std::make_shared<Mesh>();
        triangle->positions={{-1,-1,0},{1,-1,0},{0,1,0}};
        triangle->triangles={{{0,1,2}}};
        CommandBuffer commands;
        throws([&]{commands.draw(triangle);},"command buffer draw should require an active pass and pipeline");
        commands.beginPass();
        GraphicsPipeline pipeline;pipeline.state.depthTest=true;
        commands.bindPipeline(pipeline);
        commands.draw(triangle);
        commands.endPass();
        commands.execute(renderer,camera);
        expect(std::any_of(framebuffer.hdrPixels.begin(),framebuffer.hdrPixels.end(),
                           [](Vec4 color){return color.x>0.01f;}),"recorded command buffer did not draw");
        expect(!renderer.pipeline.depthTest,"command buffer did not restore renderer state");
        commands.reset();expect(commands.empty(),"command buffer reset failed");
    }

    void testBufferedIndexedDraw(){
        constexpr std::array<float,9> positions{-1,-1,0,1,-1,0,0,1,0};
        constexpr std::array<std::uint32_t,3> indices{0,1,2};
        auto vertexBuffer=std::make_shared<Buffer>(sizeof(positions),BufferUsage::Vertex);
        auto indexBuffer=std::make_shared<Buffer>(sizeof(indices),BufferUsage::Index);
        std::memcpy(vertexBuffer->bytes().data(),positions.data(),sizeof(positions));
        std::memcpy(indexBuffer->bytes().data(),indices.data(),sizeof(indices));
        Framebuffer framebuffer(64,64);
        Renderer renderer(framebuffer);
        Camera camera;camera.position={0,0,5};camera.target={0,0,0};camera.resize(64,64);
        GraphicsPipeline pipeline;
        pipeline.vertexLayout={sizeof(float)*3,{{VertexSemantic::Position,VertexFormat::Float3,0}}};
        CommandBuffer commands;commands.beginPass();commands.bindPipeline(pipeline);
        commands.drawIndexed(vertexBuffer,indexBuffer,3);commands.endPass();
        commands.execute(renderer,camera);
        expect(std::any_of(framebuffer.pixels.begin(),framebuffer.pixels.end(),
                           [](Color color){return color.r>0;}),"buffer-backed indexed draw produced no pixels");
    }

    void testComputePipeline(){
        auto output=std::make_shared<Buffer>(8,BufferUsage::Storage);
        DescriptorSet descriptors;descriptors.bindBuffer("output",output);
        auto nestedOutput=std::make_shared<Buffer>(1,BufferUsage::Storage);
        DescriptorSet nestedDescriptors;nestedDescriptors.bindBuffer("output",nestedOutput);
        ComputePipeline nested; nested.threadSafe=true;
        nested.kernel=[](const ComputeInvocation& invocation,DescriptorSet& bindings) {
            bindings.writableBuffer("output")[0]=static_cast<std::byte>(invocation.globalX+7);
        };
        ComputePipeline pipeline;pipeline.groupSizeX=2;pipeline.threadSafe=true;
        pipeline.kernel=[&](const ComputeInvocation& invocation,DescriptorSet& bindings) {
            bindings.writableBuffer("output")[invocation.globalX]=static_cast<std::byte>(invocation.globalX+1);
            if(invocation.globalX==0)nested.dispatch(1,1,1,nestedDescriptors,4);
        };
        pipeline.dispatch(4,1,1,descriptors,4);
        const auto result=output->bytes();
        for(std::size_t i=0;i<result.size();++i)
            expect(result[i]==static_cast<std::byte>(i+1),"compute dispatch global index failed");
        expect(nestedOutput->bytes()[0]==std::byte{7},"nested CPU dispatch failed");
        pipeline.dispatch(0,1,1,descriptors);
        throws([]{ComputePipeline invalid;invalid.validate();},"empty compute pipeline should fail validation");
    }

    void testRenderPassAttachments(){
        Framebuffer framebuffer(1,1,FramebufferMode::HDR);
        framebuffer.clearHDR({0.4f,0.2f,0.1f,1},0.3f);
        Renderer renderer(framebuffer);
        RenderPass load;load.colorLoad=AttachmentLoadOp::Load;load.depthLoad=AttachmentLoadOp::Load;
        load.stencilLoad=AttachmentLoadOp::Load;load.clearColor=false;load.clearDepth=false;load.clearStencil=false;
        renderer.beginPass(load);
        near(framebuffer.hdrPixels[0].x,0.4f,"load attachment unexpectedly cleared color");
        RenderPass discard;discard.colorStore=AttachmentStoreOp::DontCare;
        discard.depthStore=AttachmentStoreOp::DontCare;discard.stencilStore=AttachmentStoreOp::DontCare;
        renderer.endPass(discard);
        near(framebuffer.hdrPixels[0].x,0,"discard color store failed");
        near(framebuffer.depth[0],1,"discard depth store failed");
    }

    void testCpuBackendAndWorkerScheduler(){
        Framebuffer automatic(64,64,FramebufferMode::HDR),scalar(64,64,FramebufferMode::HDR);
        Renderer automaticRenderer(automatic),scalarRenderer(scalar);
        scalarRenderer.cpuBackendMode=CpuBackendMode::Scalar;
        RenderPass pass;pass.clearColorValue={0.13f,0.27f,0.61f,1};pass.clearDepthValue=0.73f;
        automaticRenderer.beginPass(pass);scalarRenderer.beginPass(pass);
        Mesh triangle;
        triangle.positions={{-0.9f,-0.8f,0},{0.9f,-0.8f,0},{0,0.9f,0}};
        triangle.triangles={{{0,1,2}}};
        automaticRenderer.drawMesh(triangle);scalarRenderer.drawMesh(triangle);
        expect(automatic.pixels.size()==scalar.pixels.size(),"CPU backend changed framebuffer size");
        for(std::size_t i=0;i<automatic.pixels.size();++i) {
            const Color a=automatic.pixels[i],b=scalar.pixels[i];
            expect(a.r==b.r&&a.g==b.g&&a.b==b.b&&a.a==b.a,
                   "automatic CPU backend differs from scalar raster output");
            near(automatic.hdrPixels[i].x,scalar.hdrPixels[i].x,"CPU backends differ in HDR red output");
            near(automatic.hdrPixels[i].y,scalar.hdrPixels[i].y,"CPU backends differ in HDR green output");
            near(automatic.hdrPixels[i].z,scalar.hdrPixels[i].z,"CPU backends differ in HDR blue output");
            near(automatic.hdrPixels[i].w,scalar.hdrPixels[i].w,"CPU backends differ in HDR alpha output");
            near(automatic.depth[i],scalar.depth[i],"CPU backends differ in depth output");
        }
        const bool hasAvx2=cpuBackendSupportsAvx2();
        expect(hasAvx2==cpuBackendSupportsAvx2(),"CPU feature query was not stable");

        Framebuffer maskedAutomatic(16,16),maskedScalar(16,16);
        Renderer maskedAutomaticRenderer(maskedAutomatic),maskedScalarRenderer(maskedScalar);
        maskedScalarRenderer.cpuBackendMode=CpuBackendMode::Scalar;
        Material maskedMaterial;maskedMaterial.alphaMode=AlphaMode::Mask;
        maskedMaterial.color={0.2f,0.6f,0.8f,0.6f};maskedMaterial.alphaCutoff=0.5f;
        maskedAutomaticRenderer.drawMesh(triangle,Mat4::identity(),Mat4::identity(),Mat4::identity(),
                                         &maskedMaterial);
        maskedScalarRenderer.drawMesh(triangle,Mat4::identity(),Mat4::identity(),Mat4::identity(),
                                      &maskedMaterial);
        for(std::size_t i=0;i<maskedAutomatic.pixels.size();++i) {
            const Color a=maskedAutomatic.pixels[i],b=maskedScalar.pixels[i];
            expect(a.r==b.r&&a.g==b.g&&a.b==b.b&&a.a==b.a,
                   "CPU backends differ for alpha-masked flat triangles");
            near(maskedAutomatic.hdrPixels[i].w,maskedScalar.hdrPixels[i].w,
                 "CPU backends differ in masked HDR alpha");
            near(maskedAutomatic.depth[i],maskedScalar.depth[i],
                 "CPU backends differ in masked depth");
        }

        Framebuffer serial(400,400),parallel(400,400);
        Renderer serialRenderer(serial),parallelRenderer(parallel);
        serialRenderer.workerCount=1;parallelRenderer.workerCount=4;
        Camera camera;camera.position={0,0,5};camera.target={0,0,0};camera.resize(400,400);
        auto repeatedTriangle=std::make_shared<Mesh>(triangle);
        RenderQueue queue;queue.reserve(30);
        for(int i=0;i<30;++i)queue.submit(repeatedTriangle);
        queue.execute(serialRenderer,camera);
        queue.execute(parallelRenderer,camera);
        for(std::size_t i=0;i<serial.pixels.size();++i) {
            const Color a=serial.pixels[i],b=parallel.pixels[i];
            expect(a.r==b.r&&a.g==b.g&&a.b==b.b&&a.a==b.a,
                   "C worker scheduler changed parallel render output");
            near(serial.depth[i],parallel.depth[i],"C worker scheduler changed parallel depth output");
        }
    }

    void testRenderGraphAdditionalWrites(){
        RenderDevice device;
        auto primary=device.createTarget("primary",2,2);
        auto secondary=device.createTarget("secondary",2,2);
        RenderGraph graph;graph.importTarget("primary",primary);graph.importTarget("secondary",secondary);
        graph.addPass({"write_both","primary",{}, {}, {}, {},
            [](RenderGraphContext& context){
                auto secondaryRenderer=context.rendererFor("secondary");
                secondaryRenderer.beginPass();secondaryRenderer.rect(0,0,2,2,{255,0,0,255});secondaryRenderer.endPass();
            },{"secondary"}});
        graph.addPass({"consume_secondary","primary",{"secondary"},{},{},{},
            [](RenderGraphContext&){}});
        const auto order=graph.compile();
        expect(order.size()==2&&order[0]=="write_both"&&order[1]=="consume_secondary",
               "render graph did not order an additional write dependency");
        graph.execute(device);
        expect(secondary->framebuffer->pixels[0].r==255,"render graph additional output was not rendered");

        RenderGraph reordered;reordered.createTransient("scene",1,1);
        auto output=device.createTarget("graph_output",1,1);reordered.importTarget("output",output);
        reordered.addPass({"consumer","output",{"scene"},{},{},{},[](RenderGraphContext&) {}});
        reordered.addPass({"producer","scene",{},{},{},{},[](RenderGraphContext&) {}});
        const auto reorderedPasses=reordered.compile();
        expect(reorderedPasses.size()==2&&reorderedPasses[0]=="producer"&&reorderedPasses[1]=="consumer",
               "render graph did not order a transient producer before its consumer");
        RenderGraph missingProducer;missingProducer.createTransient("missing",1,1);
        missingProducer.importTarget("output",output);
        missingProducer.addPass({"consumer","output",{"missing"},{},{},{},[](RenderGraphContext&) {}});
        throws([&]{missingProducer.compile();},"render graph accepted a transient read with no producer");

        RenderGraph aliasGraph;aliasGraph.createTransient("first",2,2);aliasGraph.createTransient("later",2,2);
        aliasGraph.importTarget("output",output);
        std::shared_ptr<Framebuffer> firstStorage,laterStorage;
        aliasGraph.addPass({"write_first","first",{},{},{},{},[&](RenderGraphContext& context){
            firstStorage=context.resource("first")->framebuffer;
        }});
        aliasGraph.addPass({"read_first","output",{"first"},{},{},{},[](RenderGraphContext&) {}});
        aliasGraph.addPass({"write_later","later",{},{},{},{},[&](RenderGraphContext& context){
            laterStorage=context.resource("later")->framebuffer;
        }});
        aliasGraph.execute(device);
        expect(firstStorage==laterStorage,"non-overlapping transient targets did not alias framebuffer storage");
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

void testBoundedAssetLoading(){
    const auto ppm=tempPath(".ppm"),obj=tempPath(".obj"),oversizedPpm=tempPath("_large.ppm");
    const auto tooManyRoots=tempPath("_roots.aether"),tooManyVertices=tempPath("_vertices.aether");
    {std::ofstream out(ppm);out<<"P3\n1 1\n255\n128 64 32\n";}
    {std::ofstream out(obj);out<<"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";}
    {std::ofstream out(oversizedPpm);out<<"P3\n1000000000 1000000000\n255\n";}
    {std::ofstream out(tooManyRoots);out<<"AETHER_SCENE 2\n100001\n";}
    {std::ofstream out(tooManyVertices);out<<"AETHER_SCENE 2\n1\nNODE \"x\" 0 0 0 0 0 0 1 1 1\n1\n4000001\n";}
    try{
        const auto texture=loadTexture(ppm);expect(texture.width==1&&texture.height==1&&texture.pixels[0].r==128,"valid PPM texture did not load");
        const auto mesh=loadOBJ(obj);expect(mesh.positions.size()==3&&mesh.triangles.size()==1,"valid OBJ mesh did not load");
        throws([&]{loadTexture(oversizedPpm);},"oversized PPM dimensions should be rejected before allocation");
        throws([&]{Scene::load(tooManyRoots);},"oversized scene root count should be rejected before allocation");
        throws([&]{Scene::load(tooManyVertices);},"oversized scene mesh count should be rejected before allocation");
    }catch(...){std::error_code ec;for(const auto& path:{ppm,obj,oversizedPpm,tooManyRoots,tooManyVertices})std::filesystem::remove(path,ec);throw;}
    std::error_code ec;for(const auto& path:{ppm,obj,oversizedPpm,tooManyRoots,tooManyVertices})std::filesystem::remove(path,ec);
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
        {"memory budgets and cache eviction",testMemoryBudgetsAndCacheEviction},
        {"gamma lookup and fused resolve",testGammaLookupAndResolve},
        {"parallel resolve matches serial",testParallelResolveMatchesSerial},
        {"parallel post-processing matches serial",testParallelPostProcessingMatchesSerial},
        {"multisample framebuffer",testMultisampleFramebuffer},
        {"multisample raster coverage",testMultisampleRasterCoverage},
        {"stencil operations",testStencilOperations},
        {"descriptor resources",testDescriptorResources},
        {"command buffer",testCommandBuffer},
        {"buffered indexed draw",testBufferedIndexedDraw},
        {"compute pipeline",testComputePipeline},
        {"render pass attachments",testRenderPassAttachments},
        {"C CPU backend and worker scheduler",testCpuBackendAndWorkerScheduler},
        {"render graph additional writes",testRenderGraphAdditionalWrites},
        {"scene serialization",testSceneRoundTrip},
        {"bounded asset loading",testBoundedAssetLoading},
        {"raycasts",testRaycasts},
        {"collision events",testCollisionEvents},
        {"input map validation",testInputMapValidation},
        {"engine lifecycle",testEngineLifecycle}
    };
    int failures=0;for(const auto& [name,test]:tests){try{test();std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& error){++failures;std::cerr<<"FAIL "<<name<<": "<<error.what()<<'\n';}catch(...){++failures;std::cerr<<"FAIL "<<name<<": unknown error\n";}}
    return failures?1:0;
}
