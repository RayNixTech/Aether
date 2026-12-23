# AetherGL: Graphics and UI

AetherGL is a CPU software renderer. It writes into an in-memory framebuffer and does not create an OpenGL, Vulkan, or Direct3D context. You can render offscreen, save an image, or present the framebuffer in a native window.

Include the module with `#include <aethergl/aethergl.hpp>`. The combined project header `<aether/aether.hpp>` also includes AetherGL.

## Main parts

- `Framebuffer` owns color, HDR color, and depth data. Its `pixels` vector contains display colors; `hdrPixels` is used for linear high-dynamic-range work.
- `Renderer` draws 2D primitives and textured meshes and runs post-processing. Set `workerCount` to `1` for serial rendering; `0` selects up to 16 workers.
- `RenderDevice` manages named render targets, resources, shaders, and diagnostics. A target owns a shared framebuffer.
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

This example uses the native window backend, which is currently implemented on Windows. The offscreen renderer can also be used without creating a `Window`; in that case, `Framebuffer::savePPM` writes the result to an image file. `Camera::resize` updates its aspect ratio. A `Scene` owns its root nodes through `shared_ptr`; a node likewise owns its children. The `Mesh` and optional `Material` are stored on nodes. Call `renderer.resolve()` after HDR rendering to tone-map and gamma-correct the result for display or saving.

## 2D drawing

Use the renderer's `rect`, `line`, `circle`, `drawTexture`, and `text` methods. Coordinates are framebuffer pixels, with the origin at the top-left. Clear the framebuffer before each frame with `framebuffer.clear(...)`. For a pixel-space target, these methods do not need a camera.

## Materials, assets, and lighting

Meshes store positions, optional normals, UV coordinates, vertex colors, triangles, and named materials. `Mesh::cube()` makes a simple built-in mesh; `generateNormals()` can create normals for a mesh. Validate user-built meshes with `Mesh::validate()`.

The asset helpers load Wavefront OBJ meshes, MTL material libraries, and textures: `loadOBJ`, `loadMTL`, and `loadTexture`. OBJ material libraries and texture paths are resolved relative to their containing files. PNG and JPEG texture decoding uses Windows Imaging Component in this build; other platforms should not assume those formats are available. `ResourceManager` provides named storage and path-based caching for meshes, textures, and materials.

`Material` supports a base color, specular and emissive terms, roughness, metallic, alpha mode, and optional color, normal, and emission textures. Texture sampling supports nearest, bilinear, trilinear, and anisotropic modes, repeat/clamp/mirror addressing, and linear or sRGB color interpretation. `Renderer::drawMesh` accepts point, spot, and directional lights, fog, and an optional shader program. Directional-light shadow maps can be rendered with `renderShadowMap`. The renderer also provides depth-based ambient occlusion, blur, tone mapping, gamma correction, and resolve operations.

## Render pipeline and device lifetime

`RenderPipeline` executes ordered `PipelinePass` entries. A pass has a name, render-pass clear settings, pipeline state, and a callback receiving the active `Renderer`. This is useful for making clear and repeatable multi-stage frames. A direct `Scene::render` call is enough for a basic scene.

Targets created by `RenderDevice` can be looked up by name, resized, or destroyed. `device.shutdown()` invalidates renderers tied to that device. Keep the device alive while using such renderers and finish rendering before shutting it down.

## Performance basics

AetherGL is a CPU renderer, so scene complexity and framebuffer size directly affect frame time. The current implementation already avoids several common costs:

- Each mesh's vertices are transformed once per draw instead of once for every triangle that uses them.
- Triangles are clipped before rasterization, then only their screen-space bounding boxes are visited.
- The depth test runs before texture sampling and lighting, so hidden fragments skip most shading work.
- `RenderQueue` sorts opaque and transparent draws separately. Transparent draws are back-to-front and do not write depth.
- A render queue can split large frames into horizontal framebuffer regions on worker threads. Small queues, small framebuffers, or shader callbacks without `threadSafe = true` render serially.
- `ResourceManager` lets multiple nodes share cached mesh and texture objects instead of loading copies.

`RenderQueue` now calculates the camera view and projection matrices once per queue execution and reuses them for each draw. For applications, reuse meshes, textures, materials, and a queue's reserved capacity where practical; avoid rebuilding assets every frame. Start with a smaller render target or lower `Window::setRenderScale` if fill rate is the bottleneck. Use `RenderDebug::statistics` and `aether_benchmark_demo` to compare draw counts, rasterized fragments, depth rejects, worker counts, and frame rate on the target machine. Worker threads have startup/synchronization cost, so more workers are not always faster.

There is no GPU acceleration: very large scenes, expensive per-fragment shaders, normal maps, many lights, and full-screen post-processing can still be costly. The current queue creates worker threads for qualifying flushes, and triangle clipping/rasterization uses temporary per-triangle data; a persistent worker pool and lower-allocation rasterizer are reasonable future optimization targets.

## UI input and scaling

Create one `UIContext` for a renderer. Call `beginFrame(mousePosition, leftMouseDown)` once each frame before controls. `button` returns true on activation; `checkbox` updates its referenced `bool`; `slider` updates its referenced value and returns whether it changed. Panels, labels, and progress bars are display-only.

For resizable windows, call `setViewport(framebufferWidth, framebufferHeight, windowWidth, windowHeight)` so rendering pixels and mouse-coordinate pixels map correctly. `setDesignSize` gives the UI a stable reference layout; `setScale` applies an additional user scale. `anchoredPosition` computes positions for the nine `UIAnchor` locations.

## Native window

`Window` supports windowed, borderless, and borderless-fullscreen modes, resizing, monitor selection, render scaling, keyboard and mouse input, and framebuffer presentation. The native window implementation is currently Windows-only. The offscreen renderer and PPM output do not require a window. See `examples/window_demo.cpp` for a full event/render loop.

## Related examples

- `examples/aether_2d_demo.cpp`: 2D primitives, responsive UI, and input.
- `examples/aether_3d_demo.cpp`: scene graph, materials, lights, and post-processing.
- `examples/aether_benchmark_demo.cpp`: rendering load and diagnostics.
- `examples/window_demo.cpp`: native presentation and window controls.

