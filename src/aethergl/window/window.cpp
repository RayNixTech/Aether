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
    struct MonitorQuery { int wanted=0,index=0;HMONITOR found=nullptr; };
    static BOOL CALLBACK collectMonitor(HMONITOR monitor,HDC,LPRECT,LPARAM data) {
        auto* query=reinterpret_cast<MonitorQuery*>(data);
        if(query->index++==query->wanted){query->found=monitor;return FALSE;}
        return TRUE;
    }
    static HMONITOR monitorForWindow(HWND hwnd,int index) {
        if(index<0)return MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST);
        MonitorQuery query{index};EnumDisplayMonitors(nullptr,nullptr,collectMonitor,reinterpret_cast<LPARAM>(&query));
        if(!query.found)throw std::out_of_range("monitor index does not exist");
        return query.found;
    }
    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        auto* self=reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            self=static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self) switch(message) {
        case WM_CLOSE: self->closeRequested=true;DestroyWindow(hwnd);return 0;
        case WM_DESTROY: self->closeRequested=true;PostQuitMessage(0);return 0;
        case WM_SIZE: self->clientWidth=LOWORD(lParam);self->clientHeight=HIWORD(lParam);return 0;
        case WM_DPICHANGED:
            if(!self->isFullscreen){const auto* suggested=reinterpret_cast<const RECT*>(lParam);SetWindowPos(hwnd,nullptr,suggested->left,suggested->top,suggested->right-suggested->left,suggested->bottom-suggested->top,SWP_NOZORDER|SWP_NOACTIVATE);}return 0;
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if(wParam<self->keys.size()) {const auto k=static_cast<std::size_t>(wParam);if(!self->keys[k])self->pressedKeys[k]=true;self->keys[k]=true;}
            if(message==WM_SYSKEYDOWN&&wParam==VK_RETURN&&(GetKeyState(VK_MENU)&0x8000)){self->toggleFullscreen();return 0;}
            break;
        case WM_KEYUP: case WM_SYSKEYUP:
            if(wParam<self->keys.size()){const auto k=static_cast<std::size_t>(wParam);if(self->keys[k])self->releasedKeys[k]=true;self->keys[k]=false;}break;
        case WM_KILLFOCUS: for(std::size_t i=0;i<self->keys.size();++i)if(self->keys[i])self->releasedKeys[i]=true;self->keys.fill(false);for(std::size_t i=0;i<self->mouseButtons.size();++i)if(self->mouseButtons[i])self->releasedMouseButtons[i]=true;self->mouseButtons.fill(false);return 0;
        case WM_MOUSEMOVE: self->mouse={static_cast<float>(static_cast<short>(LOWORD(lParam))),static_cast<float>(static_cast<short>(HIWORD(lParam)))};return 0;
        case WM_LBUTTONDOWN: if(!self->mouseButtons[0])self->pressedMouseButtons[0]=true;self->mouseButtons[0]=true;SetCapture(hwnd);return 0;
        case WM_LBUTTONUP: if(self->mouseButtons[0])self->releasedMouseButtons[0]=true;self->mouseButtons[0]=false;ReleaseCapture();return 0;
        case WM_RBUTTONDOWN: if(!self->mouseButtons[1])self->pressedMouseButtons[1]=true;self->mouseButtons[1]=true;return 0;
        case WM_RBUTTONUP: if(self->mouseButtons[1])self->releasedMouseButtons[1]=true;self->mouseButtons[1]=false;return 0;
        case WM_MBUTTONDOWN: if(!self->mouseButtons[2])self->pressedMouseButtons[2]=true;self->mouseButtons[2]=true;return 0;
        case WM_MBUTTONUP: if(self->mouseButtons[2])self->releasedMouseButtons[2]=true;self->mouseButtons[2]=false;return 0;
        case WM_ERASEBKGND:return 1;
        }
        return DefWindowProcW(hwnd,message,wParam,lParam);
    }
};

Window::Window(int w,int h,std::wstring title,bool resize,bool fullscreen,bool borderless,float scale)
    :Window(WindowOptions{w,h,std::move(title),resize,fullscreen?WindowMode::BorderlessFullscreen:(borderless?WindowMode::Borderless:WindowMode::Windowed),scale,-1}){}
Window::Window(WindowOptions o):isBorderless(o.mode!=WindowMode::Windowed),canResize(o.resizable) {
    if(o.width<=0||o.height<=0)throw std::invalid_argument("window dimensions must be positive");
    setRenderScale(o.renderScale);const auto instance=GetModuleHandleW(nullptr);static bool registered=false;
    if(!registered){WNDCLASSEXW c{};c.cbSize=sizeof(c);c.style=CS_HREDRAW|CS_VREDRAW;c.lpfnWndProc=WindowImpl::procedure;c.hInstance=instance;c.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));c.lpszClassName=WindowImpl::className;if(!RegisterClassExW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)throw std::runtime_error("RegisterClassExW failed");registered=true;}
    DWORD style=isBorderless?WS_POPUP:(WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX);if(!isBorderless&&canResize)style|=WS_THICKFRAME|WS_MAXIMIZEBOX;
    RECT r{0,0,o.width,o.height};if(!isBorderless)AdjustWindowRect(&r,style,FALSE);
    HWND hwnd=CreateWindowExW(0,WindowImpl::className,o.title.c_str(),style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,instance,this);
    if(!hwnd)throw std::runtime_error("CreateWindowExW failed");handle=hwnd;ShowWindow(hwnd,SW_SHOW);UpdateWindow(hwnd);RECT client{};GetClientRect(hwnd,&client);clientWidth=client.right;clientHeight=client.bottom;
    if(o.mode==WindowMode::BorderlessFullscreen)setFullscreen(true,o.monitorIndex);
}
Window::~Window(){if(handle&&IsWindow(static_cast<HWND>(handle)))DestroyWindow(static_cast<HWND>(handle));}
bool Window::poll(){pressedKeys.fill(false);releasedKeys.fill(false);pressedMouseButtons.fill(false);releasedMouseButtons.fill(false);MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message==WM_QUIT)closeRequested=true;TranslateMessage(&m);DispatchMessageW(&m);}return !closeRequested;}
bool Window::keyDown(int k)const{return k>=0&&k<256&&keys[static_cast<std::size_t>(k)];}
bool Window::keyPressed(int k)const{return k>=0&&k<256&&pressedKeys[static_cast<std::size_t>(k)];}
bool Window::keyReleased(int k)const{return k>=0&&k<256&&releasedKeys[static_cast<std::size_t>(k)];}
bool Window::mouseDown(MouseButton b)const{const int i=static_cast<int>(b);return i>=0&&i<static_cast<int>(mouseButtons.size())&&mouseButtons[static_cast<std::size_t>(i)];}
bool Window::mousePressed(MouseButton b)const{const int i=static_cast<int>(b);return i>=0&&i<static_cast<int>(pressedMouseButtons.size())&&pressedMouseButtons[static_cast<std::size_t>(i)];}
bool Window::mouseReleased(MouseButton b)const{const int i=static_cast<int>(b);return i>=0&&i<static_cast<int>(releasedMouseButtons.size())&&releasedMouseButtons[static_cast<std::size_t>(i)];}
int Window::renderWidth()const{return std::max(1,static_cast<int>(std::lround(clientWidth*renderScale)));}
int Window::renderHeight()const{return std::max(1,static_cast<int>(std::lround(clientHeight*renderScale)));}
void Window::setRenderScale(float s){if(!std::isfinite(s)||s<=0)throw std::invalid_argument("render scale must be finite and positive");renderScale=s;}
void Window::setSize(int w,int h){if(w<=0||h<=0)throw std::invalid_argument("window dimensions must be positive");if(!handle||isFullscreen)return;HWND hwnd=static_cast<HWND>(handle);RECT r{0,0,w,h};if(!isBorderless)AdjustWindowRect(&r,static_cast<DWORD>(GetWindowLongPtrW(hwnd,GWL_STYLE)),FALSE);SetWindowPos(hwnd,nullptr,0,0,r.right-r.left,r.bottom-r.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);}
void Window::setPosition(int x,int y){if(handle&&!isFullscreen)SetWindowPos(static_cast<HWND>(handle),nullptr,x,y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);}
void Window::center(int monitorIndex){if(!handle||isFullscreen)return;HWND hwnd=static_cast<HWND>(handle);MONITORINFO info{};info.cbSize=sizeof(info);if(!GetMonitorInfoW(WindowImpl::monitorForWindow(hwnd,monitorIndex),&info))throw std::runtime_error("GetMonitorInfoW failed");RECT r{};GetWindowRect(hwnd,&r);setPosition(info.rcWork.left+(info.rcWork.right-info.rcWork.left-(r.right-r.left))/2,info.rcWork.top+(info.rcWork.bottom-info.rcWork.top-(r.bottom-r.top))/2);}
void Window::setTitle(const std::wstring& s){if(handle&&!SetWindowTextW(static_cast<HWND>(handle),s.c_str()))throw std::runtime_error("SetWindowTextW failed");}
void Window::maximize(){if(handle)ShowWindow(static_cast<HWND>(handle),SW_MAXIMIZE);}
void Window::setFullscreen(bool enabled,int monitorIndex){if(!handle||enabled==isFullscreen)return;HWND hwnd=static_cast<HWND>(handle);if(enabled){RECT r{};GetWindowRect(hwnd,&r);savedWindowRect={r.left,r.top,r.right,r.bottom};savedStyle=static_cast<std::uintptr_t>(GetWindowLongPtrW(hwnd,GWL_STYLE));savedExtendedStyle=static_cast<std::uintptr_t>(GetWindowLongPtrW(hwnd,GWL_EXSTYLE));restoreMaximized=IsZoomed(hwnd)!=FALSE;restoreTopmost=(savedExtendedStyle&WS_EX_TOPMOST)!=0;MONITORINFO info{};info.cbSize=sizeof(info);if(!GetMonitorInfoW(WindowImpl::monitorForWindow(hwnd,monitorIndex),&info))throw std::runtime_error("GetMonitorInfoW failed");SetWindowLongPtrW(hwnd,GWL_STYLE,WS_POPUP|WS_VISIBLE);SetWindowLongPtrW(hwnd,GWL_EXSTYLE,static_cast<LONG_PTR>(savedExtendedStyle)&~WS_EX_WINDOWEDGE&~WS_EX_CLIENTEDGE);const RECT b=info.rcMonitor;if(!SetWindowPos(hwnd,HWND_TOP,b.left,b.top,b.right-b.left,b.bottom-b.top,SWP_FRAMECHANGED|SWP_NOOWNERZORDER|SWP_NOACTIVATE)){SetWindowLongPtrW(hwnd,GWL_STYLE,static_cast<LONG_PTR>(savedStyle));SetWindowLongPtrW(hwnd,GWL_EXSTYLE,static_cast<LONG_PTR>(savedExtendedStyle));throw std::runtime_error("could not enter borderless fullscreen");}isFullscreen=true;}else{SetWindowLongPtrW(hwnd,GWL_STYLE,static_cast<LONG_PTR>(savedStyle));SetWindowLongPtrW(hwnd,GWL_EXSTYLE,static_cast<LONG_PTR>(savedExtendedStyle));const int left=static_cast<int>(savedWindowRect[0]),top=static_cast<int>(savedWindowRect[1]),w=static_cast<int>(savedWindowRect[2]-savedWindowRect[0]),h=static_cast<int>(savedWindowRect[3]-savedWindowRect[1]);if(!SetWindowPos(hwnd,restoreTopmost?HWND_TOPMOST:HWND_NOTOPMOST,left,top,w,h,SWP_FRAMECHANGED|SWP_NOACTIVATE))throw std::runtime_error("could not leave borderless fullscreen");isFullscreen=false;if(restoreMaximized)ShowWindow(hwnd,SW_MAXIMIZE);}}
void Window::present(const Framebuffer& frame) {
    if(!handle||frame.width<=0||frame.height<=0||frame.pixels.empty())return;
    static_assert(sizeof(Color)==4);
    BITMAPV4HEADER info{};
    info.bV4Size=sizeof(info);
    info.bV4Width=frame.width;
    info.bV4Height=-frame.height;
    info.bV4Planes=1;
    info.bV4BitCount=32;
    info.bV4V4Compression=BI_BITFIELDS;
    info.bV4RedMask=0x000000ff;
    info.bV4GreenMask=0x0000ff00;
    info.bV4BlueMask=0x00ff0000;
    HWND hwnd=static_cast<HWND>(handle);
    RECT r{};GetClientRect(hwnd,&r);
    HDC dc=GetDC(hwnd);
    if(!dc)return;
    const auto* bitmapInfo=reinterpret_cast<const BITMAPINFO*>(&info);
    if(frame.width==r.right&&frame.height==r.bottom) {
        SetDIBitsToDevice(dc,0,0,static_cast<DWORD>(frame.width),static_cast<DWORD>(frame.height),
                          0,0,0,static_cast<UINT>(frame.height),frame.pixels.data(),bitmapInfo,
                          DIB_RGB_COLORS);
    } else {
        SetStretchBltMode(dc,HALFTONE);
        StretchDIBits(dc,0,0,r.right,r.bottom,0,0,frame.width,frame.height,
                      frame.pixels.data(),bitmapInfo,DIB_RGB_COLORS,SRCCOPY);
    }
    ReleaseDC(hwnd,dc);
}
} // namespace aethergl
#elif !defined(AETHERGL_HAS_X11)
namespace aethergl {
Window::Window(WindowOptions){throw std::runtime_error("AetherGL native windows require Win32 on Windows or X11 on Linux; the renderer itself is platform-independent");}
Window::Window(int,int,std::wstring,bool,bool,bool,float){throw std::runtime_error("AetherGL native windows require Win32 on Windows or X11 on Linux; the renderer itself is platform-independent");}
Window::~Window()=default;bool Window::poll(){return false;}void Window::present(const Framebuffer&){}bool Window::keyDown(int)const{return false;}bool Window::keyPressed(int)const{return false;}bool Window::keyReleased(int)const{return false;}bool Window::mouseDown(MouseButton)const{return false;}bool Window::mousePressed(MouseButton)const{return false;}bool Window::mouseReleased(MouseButton)const{return false;}int Window::renderWidth()const{return 0;}int Window::renderHeight()const{return 0;}void Window::setRenderScale(float){}void Window::setSize(int,int){}void Window::setPosition(int,int){}void Window::center(int){}void Window::setTitle(const std::wstring&){}void Window::maximize(){}void Window::setFullscreen(bool,int){}
} // namespace aethergl
#endif
