#include "window.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace aethergl {

struct WindowImpl {
    static constexpr wchar_t className[] = L"AetherGL.CpuWindow";

    struct MonitorQuery {
        int wantedIndex=0;
        int currentIndex=0;
        HMONITOR result=nullptr;
    };

    static BOOL CALLBACK collectMonitor(HMONITOR monitor,HDC,LPRECT,LPARAM parameter) {
        auto* query=reinterpret_cast<MonitorQuery*>(parameter);
        if(query->currentIndex++==query->wantedIndex) {
            query->result=monitor;
            return FALSE;
        }
        return TRUE;
    }

    static HMONITOR monitorForWindow(HWND hwnd,int monitorIndex) {
        if(monitorIndex<0)
            return MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST);
        MonitorQuery query{monitorIndex};
        EnumDisplayMonitors(nullptr,nullptr,collectMonitor,reinterpret_cast<LPARAM>(&query));
        if(!query.result)
            throw std::out_of_range("fullscreen monitor index does not exist");
        return query.result;
    }

    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        Window* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            self = static_cast<Window*>(create->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }

        if (self) {
            switch (message) {
                case WM_CLOSE:
                    self->closeRequested = true;
                    DestroyWindow(hwnd);
                    return 0;
                case WM_DESTROY:
                    self->closeRequested = true;
                    PostQuitMessage(0);
                    return 0;
                case WM_SIZE:
                    self->clientWidth = LOWORD(lParam);
                    self->clientHeight = HIWORD(lParam);
                    return 0;
                case WM_DPICHANGED:
                    if(!self->isFullscreen) {
                        const auto* suggested=reinterpret_cast<const RECT*>(lParam);
                        SetWindowPos(hwnd,nullptr,suggested->left,suggested->top,
                                     suggested->right-suggested->left,suggested->bottom-suggested->top,
                                     SWP_NOZORDER|SWP_NOACTIVATE);
                    }
                    return 0;
                case WM_KEYDOWN:
                case WM_SYSKEYDOWN: {
                    bool firstPress=false;
                    if (wParam < self->keys.size()) {
                        const auto key=static_cast<std::size_t>(wParam);
                        firstPress=!self->keys[key];
                        if(firstPress)self->pressedKeys[key]=true;
                        self->keys[key]=true;
                    }
                    if(firstPress&&message==WM_SYSKEYDOWN&&wParam==VK_RETURN&&
                       (GetKeyState(VK_MENU)&0x8000)) {
                        self->toggleFullscreen();
                        return 0;
                    }
                    return message==WM_SYSKEYDOWN?DefWindowProcW(hwnd,message,wParam,lParam):0;
                }
                case WM_KEYUP:
                case WM_SYSKEYUP:
                    if (wParam < self->keys.size())
                        self->keys[static_cast<std::size_t>(wParam)] = false;
                    return message==WM_SYSKEYUP?DefWindowProcW(hwnd,message,wParam,lParam):0;
                case WM_KILLFOCUS:
                    self->keys.fill(false);
                    self->mousePressed = false;
                    return 0;
                case WM_MOUSEMOVE:
                    self->mouse = {
                        static_cast<float>(static_cast<short>(LOWORD(lParam))),
                        static_cast<float>(static_cast<short>(HIWORD(lParam)))
                    };
                    return 0;
                case WM_LBUTTONDOWN:
                    self->mousePressed = true;
                    SetCapture(hwnd);
                    return 0;
                case WM_LBUTTONUP:
                    self->mousePressed = false;
                    ReleaseCapture();
                    return 0;
                case WM_ERASEBKGND:
                    return 1;
            }
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
};

Window::Window(int width,int height,std::wstring title,bool resizable,
               bool fullscreen,bool borderless,float scale)
    : Window(WindowOptions{width,height,std::move(title),resizable,
                           fullscreen?WindowMode::BorderlessFullscreen:
                           (borderless?WindowMode::Borderless:WindowMode::Windowed),scale,-1}) {}

Window::Window(WindowOptions options)
    : isBorderless(options.mode!=WindowMode::Windowed),canResize(options.resizable) {
    if (options.width <= 0 || options.height <= 0)
        throw std::invalid_argument("window dimensions must be positive");
    setRenderScale(options.renderScale);

    HINSTANCE instance = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW type{};
        type.cbSize = sizeof(type);
        type.style = CS_HREDRAW | CS_VREDRAW;
        type.lpfnWndProc = WindowImpl::procedure;
        type.hInstance = instance;
        type.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        type.lpszClassName = WindowImpl::className;
        if (!RegisterClassExW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("RegisterClassExW failed");
        registered = true;
    }

    DWORD style = isBorderless ? WS_POPUP : (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX);
    if (!isBorderless && canResize)
        style |= WS_THICKFRAME | WS_MAXIMIZEBOX;
    RECT rect{0, 0, options.width, options.height};
    if (!isBorderless)
        AdjustWindowRect(&rect, style, FALSE);

    HWND hwnd = CreateWindowExW(0, WindowImpl::className, options.title.c_str(), style,
                                CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                                rect.bottom - rect.top, nullptr, nullptr, instance, this);
    if (!hwnd)
        throw std::runtime_error("CreateWindowExW failed");

    handle = hwnd;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    RECT client{};
    GetClientRect(hwnd, &client);
    clientWidth = client.right;
    clientHeight = client.bottom;
    if(options.mode==WindowMode::BorderlessFullscreen)
        setFullscreen(true,options.monitorIndex);
}

Window::~Window() {
    if (handle && IsWindow(static_cast<HWND>(handle)))
        DestroyWindow(static_cast<HWND>(handle));
}

bool Window::poll() {
    pressedKeys.fill(false);
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT)
            closeRequested = true;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return !closeRequested;
}

bool Window::keyDown(int key) const {
    return key >= 0 && key < static_cast<int>(keys.size()) && keys[static_cast<std::size_t>(key)];
}

bool Window::keyPressed(int key) const {
    return key>=0&&key<static_cast<int>(pressedKeys.size())&&pressedKeys[static_cast<std::size_t>(key)];
}

int Window::renderWidth() const {
    return std::max(1, static_cast<int>(std::lround(clientWidth * renderScale)));
}

int Window::renderHeight() const {
    return std::max(1, static_cast<int>(std::lround(clientHeight * renderScale)));
}

void Window::setRenderScale(float scale) {
    if (!std::isfinite(scale) || scale <= 0.0f)
        throw std::invalid_argument("render scale must be finite and positive");
    renderScale = scale;
}

void Window::setSize(int width, int height) {
    if (width <= 0 || height <= 0)
        throw std::invalid_argument("window dimensions must be positive");
    if (!handle || isFullscreen)
        return;

    HWND hwnd = static_cast<HWND>(handle);
    const auto style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
    RECT rect{0, 0, width, height};
    if (!isBorderless)
        AdjustWindowRect(&rect, style, FALSE);
    SetWindowPos(hwnd, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Window::setPosition(int x,int y) {
    if(handle&&!isFullscreen)
        SetWindowPos(static_cast<HWND>(handle),nullptr,x,y,0,0,
                     SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
}

void Window::center(int monitorIndex) {
    if(!handle||isFullscreen)return;
    HWND hwnd=static_cast<HWND>(handle);
    const HMONITOR monitor=WindowImpl::monitorForWindow(hwnd,monitorIndex);
    MONITORINFO info{};info.cbSize=sizeof(info);
    if(!GetMonitorInfoW(monitor,&info))throw std::runtime_error("GetMonitorInfoW failed");
    RECT rect{};GetWindowRect(hwnd,&rect);
    const int width=rect.right-rect.left,height=rect.bottom-rect.top;
    setPosition(info.rcWork.left+(info.rcWork.right-info.rcWork.left-width)/2,
                info.rcWork.top+(info.rcWork.bottom-info.rcWork.top-height)/2);
}

void Window::setTitle(const std::wstring& title) {
    if(handle&&!SetWindowTextW(static_cast<HWND>(handle),title.c_str()))
        throw std::runtime_error("SetWindowTextW failed");
}

void Window::maximize() {
    if (handle)
        ShowWindow(static_cast<HWND>(handle), SW_MAXIMIZE);
}

void Window::setFullscreen(bool enabled,int monitorIndex) {
    if(!handle)return;
    HWND hwnd = static_cast<HWND>(handle);
    if(enabled&&isFullscreen) {
        if(monitorIndex>=0) {
            MONITORINFO info{};info.cbSize=sizeof(info);
            if(!GetMonitorInfoW(WindowImpl::monitorForWindow(hwnd,monitorIndex),&info))
                throw std::runtime_error("GetMonitorInfoW failed");
            const RECT bounds=info.rcMonitor;
            if(!SetWindowPos(hwnd,HWND_TOP,bounds.left,bounds.top,bounds.right-bounds.left,
                             bounds.bottom-bounds.top,SWP_NOOWNERZORDER|SWP_NOACTIVATE))
                throw std::runtime_error("could not move fullscreen window to the selected monitor");
        }
        return;
    }
    if(enabled==isFullscreen)return;

    if (enabled) {
        RECT current{};
        GetWindowRect(hwnd, &current);
        savedWindowRect = {current.left, current.top, current.right, current.bottom};
        savedStyle = static_cast<std::uintptr_t>(GetWindowLongPtrW(hwnd, GWL_STYLE));
        savedExtendedStyle = static_cast<std::uintptr_t>(GetWindowLongPtrW(hwnd,GWL_EXSTYLE));
        restoreMaximized=IsZoomed(hwnd)!=FALSE;
        restoreTopmost=(savedExtendedStyle&WS_EX_TOPMOST)!=0;

        MONITORINFO monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        HMONITOR monitor = WindowImpl::monitorForWindow(hwnd,monitorIndex);
        if (!GetMonitorInfoW(monitor, &monitorInfo))
            throw std::runtime_error("GetMonitorInfoW failed");

        SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(WS_POPUP | WS_VISIBLE));
        SetWindowLongPtrW(hwnd,GWL_EXSTYLE,static_cast<LONG_PTR>(savedExtendedStyle)&~WS_EX_WINDOWEDGE&~WS_EX_CLIENTEDGE);
        const RECT bounds = monitorInfo.rcMonitor;
        if(!SetWindowPos(hwnd, HWND_TOP, bounds.left, bounds.top,
                         bounds.right - bounds.left, bounds.bottom - bounds.top,
                         SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_NOACTIVATE)) {
            SetWindowLongPtrW(hwnd,GWL_STYLE,static_cast<LONG_PTR>(savedStyle));
            SetWindowLongPtrW(hwnd,GWL_EXSTYLE,static_cast<LONG_PTR>(savedExtendedStyle));
            throw std::runtime_error("could not enter borderless fullscreen");
        }
        isFullscreen = true;
        return;
    }

    SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(savedStyle));
    SetWindowLongPtrW(hwnd,GWL_EXSTYLE,static_cast<LONG_PTR>(savedExtendedStyle));
    const int left = static_cast<int>(savedWindowRect[0]);
    const int top = static_cast<int>(savedWindowRect[1]);
    const int width = static_cast<int>(savedWindowRect[2] - savedWindowRect[0]);
    const int height = static_cast<int>(savedWindowRect[3] - savedWindowRect[1]);
    const HWND zOrder=restoreTopmost?HWND_TOPMOST:HWND_NOTOPMOST;
    if(!SetWindowPos(hwnd, zOrder, left, top, width, height,
                     SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE))
        throw std::runtime_error("could not leave borderless fullscreen");
    isFullscreen = false;
    if(restoreMaximized)ShowWindow(hwnd,SW_MAXIMIZE);
}

void Window::present(const Framebuffer& frame) {
    if (!handle || frame.width <= 0 || frame.height <= 0 || frame.pixels.empty())
        return;

    std::vector<std::uint32_t> bgra(frame.pixels.size());
    for (std::size_t i = 0; i < frame.pixels.size(); ++i) {
        const Color color = frame.pixels[i];
        bgra[i] = (static_cast<std::uint32_t>(color.a) << 24) |
                  (static_cast<std::uint32_t>(color.r) << 16) |
                  (static_cast<std::uint32_t>(color.g) << 8) | color.b;
    }

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = frame.width;
    info.bmiHeader.biHeight = -frame.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    HWND hwnd = static_cast<HWND>(handle);
    RECT client{};
    GetClientRect(hwnd, &client);
    HDC dc = GetDC(hwnd);
    if (!dc)
        return;
    SetStretchBltMode(dc, HALFTONE);
    StretchDIBits(dc, 0, 0, client.right, client.bottom, 0, 0, frame.width, frame.height,
                  bgra.data(), &info, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(hwnd, dc);
}

} // namespace aethergl

#else
namespace aethergl {
Window::Window(WindowOptions) { throw std::runtime_error("AetherGL native window currently requires Win32; the renderer itself is platform-independent"); }
Window::Window(int, int, std::wstring, bool, bool, bool, float) {
    throw std::runtime_error("AetherGL native window currently requires Win32; the renderer itself is platform-independent");
}
Window::~Window() = default;
bool Window::poll() { return false; }
void Window::present(const Framebuffer&) {}
bool Window::keyDown(int) const { return false; }
bool Window::keyPressed(int) const { return false; }
int Window::renderWidth() const { return 0; }
int Window::renderHeight() const { return 0; }
void Window::setRenderScale(float) {}
void Window::setSize(int, int) {}
void Window::setPosition(int,int) {}
void Window::center(int) {}
void Window::setTitle(const std::wstring&) {}
void Window::maximize() {}
void Window::setFullscreen(bool,int) {}
} // namespace aethergl
#endif
