#if defined(__linux__) && defined(AETHERGL_HAS_X11)

#include "window.hpp"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>

namespace aethergl {
namespace {
std::string toUtf8(const std::wstring& text) {
    std::string result;
    for (wchar_t wide : text) {
        const auto code=static_cast<std::uint32_t>(wide);
        if(code<=0x7f)result.push_back(static_cast<char>(code));
        else if(code<=0x7ff) {
            result.push_back(static_cast<char>(0xc0|(code>>6)));
            result.push_back(static_cast<char>(0x80|(code&0x3f)));
        } else if(code<=0xffff) {
            result.push_back(static_cast<char>(0xe0|(code>>12)));
            result.push_back(static_cast<char>(0x80|((code>>6)&0x3f)));
            result.push_back(static_cast<char>(0x80|(code&0x3f)));
        } else if(code<=0x10ffff) {
            result.push_back(static_cast<char>(0xf0|(code>>18)));
            result.push_back(static_cast<char>(0x80|((code>>12)&0x3f)));
            result.push_back(static_cast<char>(0x80|((code>>6)&0x3f)));
            result.push_back(static_cast<char>(0x80|(code&0x3f)));
        }
    }
    return result;
}

int virtualKey(KeySym symbol) {
    if((symbol>=XK_a&&symbol<=XK_z)||(symbol>=XK_A&&symbol<=XK_Z))
        return static_cast<int>(symbol> XK_Z?symbol-('a'-'A'):symbol);
    if(symbol>=XK_0&&symbol<=XK_9)return static_cast<int>(symbol);
    if(symbol>=XK_F1&&symbol<=XK_F12)return 0x70+static_cast<int>(symbol-XK_F1);
    switch(symbol) {
        case XK_space:return 0x20;
        case XK_Return:case XK_KP_Enter:return 0x0d;
        case XK_Escape:return 0x1b;
        case XK_BackSpace:return 0x08;
        case XK_Tab:case XK_ISO_Left_Tab:return 0x09;
        case XK_Shift_L:case XK_Shift_R:return 0x10;
        case XK_Control_L:case XK_Control_R:return 0x11;
        case XK_Alt_L:case XK_Alt_R:case XK_Meta_L:case XK_Meta_R:return 0x12;
        case XK_Left:return 0x25;
        case XK_Up:return 0x26;
        case XK_Right:return 0x27;
        case XK_Down:return 0x28;
        case XK_Home:return 0x24;
        case XK_End:return 0x23;
        case XK_Page_Up:return 0x21;
        case XK_Page_Down:return 0x22;
        case XK_Insert:return 0x2d;
        case XK_Delete:return 0x2e;
        case XK_Caps_Lock:return 0x14;
        case XK_KP_0:case XK_KP_Insert:return '0';
        case XK_KP_1:case XK_KP_End:return '1';
        case XK_KP_2:case XK_KP_Down:return '2';
        case XK_KP_3:case XK_KP_Page_Down:return '3';
        case XK_KP_4:case XK_KP_Left:return '4';
        case XK_KP_5:case XK_KP_Begin:return '5';
        case XK_KP_6:case XK_KP_Right:return '6';
        case XK_KP_7:case XK_KP_Home:return '7';
        case XK_KP_8:case XK_KP_Up:return '8';
        case XK_KP_9:case XK_KP_Page_Up:return '9';
        default:return -1;
    }
}

unsigned long componentPixel(unsigned char value,unsigned long mask) {
    if(!mask)return 0;
    const unsigned shift=std::countr_zero(mask);
    const unsigned long maximum=mask>>shift;
    return (((static_cast<unsigned long>(value)*maximum+127)/255)<<shift)&mask;
}
}

struct WindowImpl {
    Window* owner=nullptr;
    Display* display=nullptr;
    ::Window nativeWindow=0;
    GC graphics=nullptr;
    Atom deleteMessage=0;

    ~WindowImpl() {
        if(!display)return;
        if(graphics)XFreeGC(display,graphics);
        if(nativeWindow)XDestroyWindow(display,nativeWindow);
        XCloseDisplay(display);
    }

    void clearInput() {
        for(std::size_t i=0;i<owner->keys.size();++i)if(owner->keys[i])owner->releasedKeys[i]=true;
        owner->keys.fill(false);
        for(std::size_t i=0;i<owner->mouseButtons.size();++i)
            if(owner->mouseButtons[i])owner->releasedMouseButtons[i]=true;
        owner->mouseButtons.fill(false);
    }

    void sendWindowState(Atom action,Atom first,Atom second=0) {
        XEvent event{};
        event.xclient.type=ClientMessage;
        event.xclient.window=nativeWindow;
        event.xclient.message_type=XInternAtom(display,"_NET_WM_STATE",False);
        event.xclient.format=32;
        event.xclient.data.l[0]=action;
        event.xclient.data.l[1]=static_cast<long>(first);
        event.xclient.data.l[2]=static_cast<long>(second);
        event.xclient.data.l[3]=1;
        XSendEvent(display,DefaultRootWindow(display),False,
                   SubstructureRedirectMask|SubstructureNotifyMask,&event);
    }
};

Window::Window(int width,int height,std::wstring title,bool resizable,
               bool fullscreen,bool borderless,float scale)
    :Window(WindowOptions{width,height,std::move(title),resizable,
        fullscreen?WindowMode::BorderlessFullscreen:(borderless?WindowMode::Borderless:WindowMode::Windowed),
        scale,-1}){}

Window::Window(WindowOptions options)
    :isBorderless(options.mode!=WindowMode::Windowed),canResize(options.resizable) {
    if(options.width<=0||options.height<=0)throw std::invalid_argument("window dimensions must be positive");
    setRenderScale(options.renderScale);
    auto state=std::make_unique<WindowImpl>();
    state->owner=this;
    state->display=XOpenDisplay(nullptr);
    if(!state->display)throw std::runtime_error("could not open the X11 display; check DISPLAY or XWayland");
    const int screen=DefaultScreen(state->display);
    state->nativeWindow=XCreateSimpleWindow(state->display,RootWindow(state->display,screen),
        0,0,static_cast<unsigned>(options.width),static_cast<unsigned>(options.height),0,
        BlackPixel(state->display,screen),BlackPixel(state->display,screen));
    if(!state->nativeWindow)throw std::runtime_error("could not create the X11 window");
    XSelectInput(state->display,state->nativeWindow,StructureNotifyMask|ExposureMask|KeyPressMask|
        KeyReleaseMask|ButtonPressMask|ButtonReleaseMask|PointerMotionMask|FocusChangeMask);
    state->deleteMessage=XInternAtom(state->display,"WM_DELETE_WINDOW",False);
    XSetWMProtocols(state->display,state->nativeWindow,&state->deleteMessage,1);
    const std::string title=toUtf8(options.title);
    XStoreName(state->display,state->nativeWindow,title.c_str());

    if(isBorderless) {
        struct MotifHints { unsigned long flags,functions,decorations;long inputMode;unsigned long status; } hints{};
        hints.flags=2;
        hints.decorations=0;
        const Atom motifHints=XInternAtom(state->display,"_MOTIF_WM_HINTS",False);
        XChangeProperty(state->display,state->nativeWindow,motifHints,motifHints,32,
                        PropModeReplace,reinterpret_cast<unsigned char*>(&hints),5);
    }
    if(!canResize) {
        XSizeHints hints{};
        hints.flags=PMinSize|PMaxSize;
        hints.min_width=hints.max_width=options.width;
        hints.min_height=hints.max_height=options.height;
        XSetWMNormalHints(state->display,state->nativeWindow,&hints);
    }
    state->graphics=XCreateGC(state->display,state->nativeWindow,0,nullptr);
    if(!state->graphics)throw std::runtime_error("could not create the X11 graphics context");
    handle=state.release();
    clientWidth=options.width;
    clientHeight=options.height;
    auto* impl=static_cast<WindowImpl*>(handle);
    XMapWindow(impl->display,impl->nativeWindow);
    XFlush(impl->display);
    if(options.mode==WindowMode::BorderlessFullscreen)setFullscreen(true,options.monitorIndex);
}

Window::~Window(){delete static_cast<WindowImpl*>(handle);handle=nullptr;}

bool Window::poll() {
    pressedKeys.fill(false);
    releasedKeys.fill(false);
    pressedMouseButtons.fill(false);
    releasedMouseButtons.fill(false);
    auto* impl=static_cast<WindowImpl*>(handle);
    if(!impl)return false;
    while(XPending(impl->display)) {
        XEvent event{};
        XNextEvent(impl->display,&event);
        if(event.type==KeyRelease&&XPending(impl->display)) {
            XEvent next{};
            XPeekEvent(impl->display,&next);
            if(next.type==KeyPress&&next.xkey.keycode==event.xkey.keycode&&next.xkey.time==event.xkey.time)
                continue;
        }
        switch(event.type) {
            case ClientMessage:
                if(static_cast<Atom>(event.xclient.data.l[0])==impl->deleteMessage)closeRequested=true;
                break;
            case DestroyNotify:closeRequested=true;break;
            case ConfigureNotify:
                clientWidth=event.xconfigure.width;
                clientHeight=event.xconfigure.height;
                break;
            case KeyPress:case KeyRelease: {
                const int key=virtualKey(XLookupKeysym(&event.xkey,0));
                if(key<0||key>=static_cast<int>(keys.size()))break;
                const auto index=static_cast<std::size_t>(key);
                if(event.type==KeyPress) {
                    if(!keys[index])pressedKeys[index]=true;
                    keys[index]=true;
                } else {
                    if(keys[index])releasedKeys[index]=true;
                    keys[index]=false;
                }
                break;
            }
            case MotionNotify:
                mouse={static_cast<float>(event.xmotion.x),static_cast<float>(event.xmotion.y)};
                break;
            case ButtonPress:case ButtonRelease: {
                int button=-1;
                if(event.xbutton.button==Button1)button=0;
                else if(event.xbutton.button==Button3)button=1;
                else if(event.xbutton.button==Button2)button=2;
                if(button<0)break;
                const auto index=static_cast<std::size_t>(button);
                if(event.type==ButtonPress) {
                    if(!mouseButtons[index])pressedMouseButtons[index]=true;
                    mouseButtons[index]=true;
                } else {
                    if(mouseButtons[index])releasedMouseButtons[index]=true;
                    mouseButtons[index]=false;
                }
                break;
            }
            case FocusOut:impl->clearInput();break;
            default:break;
        }
    }
    return !closeRequested;
}

bool Window::keyDown(int key)const{return key>=0&&key<256&&keys[static_cast<std::size_t>(key)];}
bool Window::keyPressed(int key)const{return key>=0&&key<256&&pressedKeys[static_cast<std::size_t>(key)];}
bool Window::keyReleased(int key)const{return key>=0&&key<256&&releasedKeys[static_cast<std::size_t>(key)];}
bool Window::mouseDown(MouseButton button)const{const int index=static_cast<int>(button);return index>=0&&index<3&&mouseButtons[static_cast<std::size_t>(index)];}
bool Window::mousePressed(MouseButton button)const{const int index=static_cast<int>(button);return index>=0&&index<3&&pressedMouseButtons[static_cast<std::size_t>(index)];}
bool Window::mouseReleased(MouseButton button)const{const int index=static_cast<int>(button);return index>=0&&index<3&&releasedMouseButtons[static_cast<std::size_t>(index)];}
int Window::renderWidth()const{return std::max(1,static_cast<int>(std::lround(clientWidth*renderScale)));}
int Window::renderHeight()const{return std::max(1,static_cast<int>(std::lround(clientHeight*renderScale)));}
void Window::setRenderScale(float scale){if(!std::isfinite(scale)||scale<=0)throw std::invalid_argument("render scale must be finite and positive");renderScale=scale;}

void Window::present(const Framebuffer& frame) {
    auto* impl=static_cast<WindowImpl*>(handle);
    if(!impl||frame.width<=0||frame.height<=0||frame.pixels.empty())return;
    XImage* image=XCreateImage(impl->display,DefaultVisual(impl->display,DefaultScreen(impl->display)),
        static_cast<unsigned>(DefaultDepth(impl->display,DefaultScreen(impl->display))),ZPixmap,0,nullptr,
        static_cast<unsigned>(frame.width),static_cast<unsigned>(frame.height),32,0);
    if(!image)throw std::runtime_error("could not create an X11 framebuffer image");
    const auto rowBytes=static_cast<std::size_t>(image->bytes_per_line);
    if(static_cast<std::size_t>(frame.height)>std::numeric_limits<std::size_t>::max()/rowBytes) {
        XDestroyImage(image);
        throw std::length_error("X11 framebuffer image is too large");
    }
    image->data=static_cast<char*>(std::calloc(rowBytes,static_cast<std::size_t>(frame.height)));
    if(!image->data) {
        XDestroyImage(image);
        throw std::bad_alloc();
    }
    const std::size_t pixels=std::min(frame.pixels.size(),static_cast<std::size_t>(frame.width)*frame.height);
    for(std::size_t index=0;index<pixels;++index) {
        const Color color=frame.pixels[index];
        const unsigned long pixel=componentPixel(color.r,image->red_mask)|
            componentPixel(color.g,image->green_mask)|componentPixel(color.b,image->blue_mask);
        XPutPixel(image,static_cast<int>(index%static_cast<std::size_t>(frame.width)),
                  static_cast<int>(index/static_cast<std::size_t>(frame.width)),pixel);
    }
    XPutImage(impl->display,impl->nativeWindow,impl->graphics,image,0,0,0,0,
              static_cast<unsigned>(frame.width),static_cast<unsigned>(frame.height));
    XFlush(impl->display);
    XDestroyImage(image);
}

void Window::setSize(int width,int height) {
    if(width<=0||height<=0)throw std::invalid_argument("window dimensions must be positive");
    auto* impl=static_cast<WindowImpl*>(handle);
    if(!impl||isFullscreen)return;
    XResizeWindow(impl->display,impl->nativeWindow,static_cast<unsigned>(width),static_cast<unsigned>(height));
    XFlush(impl->display);
}
void Window::setPosition(int x,int y) {
    auto* impl=static_cast<WindowImpl*>(handle);
    if(impl&&!isFullscreen){XMoveWindow(impl->display,impl->nativeWindow,x,y);XFlush(impl->display);}
}
void Window::center(int monitorIndex) {
    if(monitorIndex>0)throw std::out_of_range("X11 window backend supports the primary screen only");
    auto* impl=static_cast<WindowImpl*>(handle);
    if(!impl||isFullscreen)return;
    const int screen=DefaultScreen(impl->display);
    setPosition((DisplayWidth(impl->display,screen)-clientWidth)/2,
                (DisplayHeight(impl->display,screen)-clientHeight)/2);
}
void Window::setTitle(const std::wstring& title) {
    auto* impl=static_cast<WindowImpl*>(handle);
    if(impl){const std::string utf8=toUtf8(title);XStoreName(impl->display,impl->nativeWindow,utf8.c_str());XFlush(impl->display);}
}
void Window::maximize() {
    auto* impl=static_cast<WindowImpl*>(handle);
    if(!impl)return;
    impl->sendWindowState(1,XInternAtom(impl->display,"_NET_WM_STATE_MAXIMIZED_VERT",False),
                          XInternAtom(impl->display,"_NET_WM_STATE_MAXIMIZED_HORZ",False));
    XFlush(impl->display);
}
void Window::setFullscreen(bool enabled,int monitorIndex) {
    if(monitorIndex>0)throw std::out_of_range("X11 window backend supports the primary screen only");
    auto* impl=static_cast<WindowImpl*>(handle);
    if(!impl||enabled==isFullscreen)return;
    impl->sendWindowState(enabled?1:0,XInternAtom(impl->display,"_NET_WM_STATE_FULLSCREEN",False));
    XFlush(impl->display);
    isFullscreen=enabled;
}
} // namespace aethergl

#endif
