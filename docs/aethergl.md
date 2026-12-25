# AetherGL: Graphics and UI

AetherGL is a CPU software renderer. It writes into an in-memory framebuffer and does not create an OpenGL, Vulkan, or Direct3D context. You can render offscreen, save an image, or present the framebuffer in a native window.

Include the module with `#include <aethergl/aethergl.hpp>`. The combined project header `<aether/aether.hpp>` also includes AetherGL.

## Main parts

- `Framebuffer` owns display color and depth data, with optional HDR color. Its `pixels` vector contains display colors; `hdrPixels` is present in HDR mode for linear high-dynamic-range work. `memoryUsageBytes()` reports the allocated framebuffer storage.
- `Renderer` draws 2D primitives and textured meshes and runs post-processing. Set `workerCount` to `1` for serial rendering; `0` selects up to 16 workers.
- `AetherShaderCompiler` compiles Aether's `.ashader` source format into CPU fragment callbacks; C++ shader callbacks remain available for code-defined programs.
- `RenderDevice` manages named render targets, resources, shaders, and diagnostics. A target owns a shared framebuffer.
- `RenderDeviceOptions` controls the default worker count, opaque sorting, and maximum target size.
- `RenderGraph` declares render resources, pass outputs, read dependencies, and explicit pass ordering.
- `Mesh`, `Material`, `Texture`, and light types describe renderable content.
- `Scene`, `Node`, and `Camera` provide a small scene graph and camera transforms.
- `UIContext` draws interactive controls into the renderer's framebuffer.
- `Window` presents a framebuffer and reports input on supported native platforms.

## Windowed 3D example

```cpp
#include <aethergl/aethergl.hpp>
#include <memory>

int main() {
    using namespace aethergl;
    Window window(WindowOptions{640, 360, L"AetherGL example", true});
    RenderDevice device;
    auto target = device.createTarget("main", window.renderWidth(), window.renderHeight());
    auto renderer = device.createRenderer("main");

    Camera camera;
    camera.position = {0, 0, 4};
    camera.target = {0, 0, 0};
    camera.resize(target->framebuffer->width, target->framebuffer->height);

    auto cube = std::make_shared<Mesh>(Mesh::cube(1.5f));
    auto node = std::make_shared<Node>();
    node->mesh = cube;
    Material material;
    material.color = {0.4f, 0.7f, 1.0f, 1.0f};
    node->material = material;
    Scene scene;
    scene.add(node);

    std::vector<PointLight> lights{{{2, 3, 3}, {1, 0.85f, 0.7f}, 1.3f, 9}};
    while (window.poll()) {
        if (target->framebuffer->width != window.renderWidth() ||
            target->framebuffer->height != window.renderHeight()) {
            target->resize(window.renderWidth(), window.renderHeight());
            camera.resize(target->framebuffer->width, target->framebuffer->height);
        }

        target->framebuffer->clear({12, 16, 27, 255});
        scene.render(renderer, camera, lights);
        renderer.resolve();
        window.present(*target->framebuffer);
    }
    device.shutdown();
}
```

This example uses a native window backend, implemented on Windows and Linux (X11/XWayland). The offscreen renderer can also be used without creating a `Window`; in that case, `Framebuffer::savePPM` writes the result to an image file. `Camera::resize` updates its aspect ratio. A `Scene` owns its root nodes through `shared_ptr`; a node likewise owns its children. The `Mesh` and optional `Material` are stored on nodes. Call `renderer.resolve()` after HDR rendering to tone-map and gamma-correct the result for display or saving.

## 2D drawing

Use the renderer's `rect`, `line`, `circle`, `drawTexture`, and `text` methods. Coordinates are framebuffer pixels, with the origin at the top-left. Clear the framebuffer before each frame with `framebuffer.clear(...)`. For a pixel-space target, these methods do not need a camera.

## Materials, assets, and lighting

Meshes store positions, optional normals, UV coordinates, vertex colors, triangles, and named materials. `Mesh::cube()` makes a simple built-in mesh; `generateNormals()` can create normals for a mesh. Validate user-built meshes with `Mesh::validate()`.

The asset helpers load Wavefront OBJ meshes, MTL material libraries, and textures: `loadOBJ`, `loadMTL`, and `loadTexture`. OBJ material libraries and texture paths are resolved relative to their containing files. PNG and JPEG decoding uses Windows Imaging Component on Windows and optional libpng/libjpeg support on Linux. PPM loading is available on every platform. `ResourceManager` provides named storage and path-based caching for meshes, textures, and materials.

`Material` supports a base color, specular and emissive terms, roughness, metallic, alpha mode, and optional color, normal, and emission textures. Texture sampling supports nearest, bilinear, trilinear, and anisotropic modes, repeat/clamp/mirror addressing, and linear or sRGB color interpretation. `Renderer::drawMesh` accepts point, spot, and directional lights, fog, and an optional shader program. Directional-light shadow maps can be rendered with `renderShadowMap`. The renderer also provides depth-based ambient occlusion, blur, tone mapping, gamma correction, and resolve operations.

## Aether shader format

`.ashader` is Aether's versioned, line-based fragment shader format. Version 1 uses the default mesh vertex transform, typed uniforms, and a sequence of fragment operations. Available fragment sources are `base_color`, `normal`, `uv`, `depth`, and `constant <uniform>`. `multiply <uniform>`, `add <uniform>`, and `alpha <float-uniform>` modify the current color. `multiply` and `add` accept float, vec3, or vec4 uniforms; `constant` accepts vec3 or vec4. See [warm_tint.ashader](../examples/shaders/warm_tint.ashader).

```cpp
auto shader = device.shaders().load("examples/shaders/warm_tint.ashader");
node->shader = shader;
shader->set("tint", Vec4{0.6f, 0.8f, 1.0f, 1.0f});
```

## Render pipeline and graph

`RenderPipeline` executes ordered `PipelinePass` entries. A pass has a name, render-pass clear settings, pipeline state, and a callback receiving the active `Renderer`. This is useful for making clear and repeatable multi-stage frames. A direct `Scene::render` call is enough for a basic scene.

`RenderGraph` adds named imported or transient targets, per-pass read lists, output targets, and optional `after` dependencies. `compile()` validates resources and returns a stable topological order; `execute(device)` creates a renderer for each output and runs each callback. `createTransient` accepts an optional framebuffer mode, so intermediate targets can use compact storage. Use it when passes share intermediate framebuffers or need explicit dependencies. `RenderPipeline` remains the simpler ordered-pass API.

```cpp
RenderDevice device(RenderDeviceOptions{.defaultWorkerCount=4,
                                         .maxTargetPixels=3840ull*2160ull,
                                         .sortOpaqueFrontToBack=true});
auto windowTarget=device.createTarget("window",1280,720);
RenderGraph graph;
graph.createTransient("scene",1280,720);
graph.importTarget("window",windowTarget);
graph.addPass({"scene", "scene", {}, {}, {}, {},
    [](RenderGraphContext& pass){ /* scene drawing */ }});
graph.addPass({"present", "window", {"scene"}, {}, {}, {},
    [](RenderGraphContext& pass){ /* read pass.resource("scene") */ }});
graph.execute(device);
```

For many copies of one mesh, submit a transform batch with `RenderQueue::submitInstances(mesh, transforms, material)`. One submission carries the shared mesh/material state and all model transforms.

Targets created by `RenderDevice` can be looked up by name, resized, or destroyed. `device.shutdown()` invalidates renderers tied to that device. Keep the device alive while using such renderers and finish rendering before shutting it down.

## Performance basics

AetherGL is a CPU renderer, so scene complexity and framebuffer size directly affect frame time. The current implementation already avoids several common costs:

- Each mesh's vertices are transformed once per visible draw command and shared across tiles instead of being transformed again for every tile.
- `RenderQueue` tests a per-mesh bounding sphere against the camera frustum and skips objects that cannot be visible.
- Triangles are clipped before rasterization, then only their screen-space bounding boxes are visited. Clipping uses stack storage, and fixed-point subpixel edge values advance incrementally across each row.
- The depth test runs before texture sampling and lighting, so hidden fragments skip most shading work.
- `RenderQueue` sorts opaque and transparent draws separately. Transparent draws are back-to-front and do not write depth.
- Large queues split the active render area into a 2D grid with about two tiles per worker. A persistent worker pool pulls tiles dynamically, which helps balance scenes whose geometry is unevenly distributed across the framebuffer. Workers start only when parallel rendering needs them, and the pool grows only to the requested worker count. Worker count and opaque front-to-back sorting can be set in `RenderDeviceOptions` or on a `Renderer`.
- `ResourceManager` lets multiple nodes share cached mesh and texture objects instead of loading copies.
- Queue execution validates each unique mesh and material once per flush instead of repeating that work in each worker. The queue checks each shared texture's alpha once when classifying commands. The rasterizer uses an sRGB lookup table, skips unused normal work on unlit draws, and reuses perspective-correct interpolation weights per fragment.

`RenderQueue` calculates camera view and projection matrices once per flush, prepares visible command vertices once, and reuses them across framebuffer tiles. Reuse queues with `clear()` and `reserve()` when you submit a similar number of commands each frame. Reuse meshes, textures, and materials, and avoid rebuilding assets every frame. Start with a smaller render target or lower `Window::setRenderScale` if fill rate is the bottleneck. Use `RenderDebug::statistics` and `aether_benchmark_demo` to compare draw counts, rasterized fragments, depth rejects, culling, worker counts, and CPU render-time median/P95 on the target machine. Worker synchronization still has a cost, so more workers are not always faster.

For lower memory use, select compact framebuffer storage when creating a device:

```cpp
RenderDeviceOptions options;
options.framebufferMode = FramebufferMode::Compact;
options.maxTargetPixels = 1920ull * 1080ull;
RenderDevice device(options);
```

Compact mode keeps 8-bit RGBA display color and 32-bit depth and skips the 16-byte-per-pixel HDR buffer. HDR mode remains the default. Compact mode is useful for classic CPU rendering and smaller memory budgets; its color operations clamp to display range, so HDR highlights are not retained. `Framebuffer::memoryUsageBytes()` can be used to inspect each target's current allocated storage. Blur now uses one temporary color buffer, and ambient occlusion reads the framebuffer in place instead of copying its color and depth buffers.

The renderer is CPU based, so large targets and expensive fragment work still cost CPU time. Parallel rendering repeats triangle setup across tiles; use the benchmark and render scale to find a suitable worker count and resolution. The benchmark reports CPU render median and 95th-percentile time over a rolling sample, as well as draw, fragment, depth-reject, culling, and worker counts.

## UI input and scaling

Create one `UIContext` for a renderer. Call `beginFrame(mousePosition, leftMouseDown)` once each frame before controls. `button` returns true on activation; `checkbox` updates its referenced `bool`; `slider` updates its referenced value and returns whether it changed. Panels, labels, and progress bars are display-only.

For resizable windows, call `setViewport(framebufferWidth, framebufferHeight, windowWidth, windowHeight)` so rendering pixels and mouse-coordinate pixels map correctly. `setDesignSize` gives the UI a stable reference layout; `setScale` applies an additional user scale. `anchoredPosition` computes positions for the nine `UIAnchor` locations.

## Native window

`Window` supports windowed, borderless, and borderless-fullscreen modes, resizing, render scaling, keyboard and mouse input, and framebuffer presentation. Native windows use Win32 on Windows and X11 on Linux; Linux currently uses the primary X screen and works under Wayland through XWayland. The offscreen renderer and PPM output do not require a window. See `examples/window_demo.cpp` for a full event/render loop.

`InputMap` maps action names to virtual keys and left, right, or middle mouse buttons. Query `down`, `pressed`, or `released` after calling `Window::poll()` each frame. `pressed` and `released` are one-frame edges. `bindAxis` assigns negative and positive keys; `axis` and `value` return a value clamped to `[-1,1]`. `Window::inputSnapshot()` provides a platform-independent state object that can also be evaluated directly by `InputMap`.

```cpp
aethergl::InputMap input;
input.bindKey("move_forward", 0x57); // W
input.bindKey("jump", 0x20);         // Space
input.bindAxis("move_x", 0x41, 0x44); // A, D
input.bindMouseButton("fire", aethergl::MouseButton::Left);

window.poll();
if (input.down("move_forward", window)) movePlayer();
if (input.pressed("jump", window)) jump();
if (input.released("fire", window)) stopFiring();
player.moveHorizontal(input.axis("move_x", window));
```

`Scene::save(path)` writes a versioned scene file containing node hierarchy, transforms, meshes, materials, texture pixels, Aether shader source, and current shader uniform values; `Scene::load(path)` compiles and restores those Aether shaders. Camera, lights, and fog are passed separately to `Scene::render`, so they are not part of the saved scene. C++ shader callbacks cannot be serialized, so saving a scene with a C++ callback shader throws an exception.

```cpp
scene.save("level.aether");
auto loaded = aethergl::Scene::load("level.aether");
```

## Related examples

- `examples/aether_2d_demo.cpp`: 2D primitives, responsive UI, and input.
- `examples/aether_3d_demo.cpp`: scene graph, materials, lights, and post-processing.
- `examples/aether_benchmark_demo.cpp`: rendering load and diagnostics.
- `examples/window_demo.cpp`: native presentation and window controls.
