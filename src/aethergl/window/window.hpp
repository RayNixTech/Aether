#pragma once

#include <aethergl/types.hpp>

#include <array>
#include <cstdint>
#include <string>

namespace aethergl {

enum class WindowMode {
    Windowed,
    Borderless,
    BorderlessFullscreen
};
enum class MouseButton { Left=0,Right=1,Middle=2 };
struct InputSnapshot {
    std::array<bool,256> keysDown{},keysPressed{},keysReleased{};
    std::array<bool,3> mouseDown{},mousePressed{},mouseReleased{};
};

struct WindowOptions {
    int width=800;
    int height=600;
    std::wstring title=L"AetherGL";
    bool resizable=true;
    WindowMode mode=WindowMode::Windowed;
    float renderScale=1.0f;
    int monitorIndex=-1;
};

class Window {
public:
    explicit Window(WindowOptions options);
    Window(int width, int height, std::wstring title=L"AetherGL", bool resizable=false,
           bool fullscreen=false, bool borderless=false, float renderScale=1.0f);
    ~Window();
    Window(const Window&)=delete;
    Window& operator=(const Window&)=delete;

    bool poll();
    void present(const Framebuffer& framebuffer);
    bool shouldClose() const { return closeRequested; }
    bool keyDown(int virtualKey) const;
    bool keyPressed(int virtualKey) const;
    bool keyReleased(int virtualKey) const;
    bool mouseDown() const { return mouseButtons[0]; }
    bool mouseDown(MouseButton button) const;
    bool mousePressed(MouseButton button) const;
    bool mouseReleased(MouseButton button) const;
    InputSnapshot inputSnapshot() const{return {keys,pressedKeys,releasedKeys,mouseButtons,pressedMouseButtons,releasedMouseButtons};}
    Vec2 mousePosition() const { return mouse; }
    int width() const { return clientWidth; }
    int height() const { return clientHeight; }
    int renderWidth() const;
    int renderHeight() const;
    void setRenderScale(float scale);
    void setSize(int width,int height);
    void setPosition(int x,int y);
    void center(int monitorIndex=-1);
    void setTitle(const std::wstring& title);
    void maximize();
    void setFullscreen(bool enabled,int monitorIndex=-1);
    void toggleFullscreen(int monitorIndex=-1) { setFullscreen(!isFullscreen,monitorIndex); }
    bool fullscreen() const { return isFullscreen; }

private:
    friend struct WindowImpl;
    void* handle=nullptr;
    int clientWidth=0, clientHeight=0;
    bool closeRequested=false;
    bool isFullscreen=false, isBorderless=false, canResize=false;
    bool restoreMaximized=false, restoreTopmost=false;
    std::uintptr_t savedStyle=0, savedExtendedStyle=0;
    std::array<long,4> savedWindowRect{};
    float renderScale=1.0f;
    Vec2 mouse{};
    std::array<bool,256> keys{}, pressedKeys{};
    std::array<bool,256> releasedKeys{};
    std::array<bool,3> mouseButtons{},pressedMouseButtons{},releasedMouseButtons{};
};

} // namespace aethergl
