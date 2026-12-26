#include "ui.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace aethergl {
UIContext::UIContext(Renderer& renderer_):renderer(renderer_) {
    viewportWidth_=std::max(1,renderer.framebuffer.width);
    viewportHeight_=std::max(1,renderer.framebuffer.height);
    inputWidth_=designWidth_=viewportWidth_;
    inputHeight_=designHeight_=viewportHeight_;
}

void UIContext::setViewport(int renderWidth,int renderHeight,int logicalWidth,int logicalHeight) {
    if(renderWidth<=0||renderHeight<=0)throw std::invalid_argument("UI viewport dimensions must be positive");
    if(logicalWidth<=0)logicalWidth=renderWidth;
    if(logicalHeight<=0)logicalHeight=renderHeight;
    if(!externalViewport_&&!designSizeSet_){designWidth_=logicalWidth;designHeight_=logicalHeight;}
    viewportWidth_=renderWidth;viewportHeight_=renderHeight;
    inputWidth_=logicalWidth;inputHeight_=logicalHeight;
    externalViewport_=true;
    updateScale();
}

void UIContext::setDesignSize(int width,int height) {
    if(width<=0||height<=0)throw std::invalid_argument("UI design dimensions must be positive");
    designWidth_=width;designHeight_=height;designSizeSet_=true;updateScale();
}

void UIContext::setScale(float value) {
    if(!std::isfinite(value)||value<=0)throw std::invalid_argument("UI scale must be finite and positive");
    userScale_=value;updateScale();
}

void UIContext::updateScale() {
    const float fitX=viewportWidth_/static_cast<float>(std::max(1,designWidth_));
    const float fitY=viewportHeight_/static_cast<float>(std::max(1,designHeight_));
    scale_=std::max(0.01f,std::min(fitX,fitY)*userScale_);
}

int UIContext::pixel(float value)const {return static_cast<int>(std::lround(value*scale_));}
int UIContext::fontScale(int value)const {return std::max(1,pixel(static_cast<float>(value)));}
Vec2 UIContext::logicalViewportSize()const {return {viewportWidth_/scale_,viewportHeight_/scale_};}

Vec2 UIContext::anchoredPosition(float offsetX,float offsetY,float width,float height,UIAnchor anchor)const {
    const Vec2 viewport=logicalViewportSize();
    float x=offsetX,y=offsetY;
    switch(anchor){
        case UIAnchor::TopCenter:case UIAnchor::Center:case UIAnchor::BottomCenter:x=(viewport.x-width)*0.5f+offsetX;break;
        case UIAnchor::TopRight:case UIAnchor::CenterRight:case UIAnchor::BottomRight:x=viewport.x-width-offsetX;break;
        default:break;
    }
    switch(anchor){
        case UIAnchor::CenterLeft:case UIAnchor::Center:case UIAnchor::CenterRight:y=(viewport.y-height)*0.5f+offsetY;break;
        case UIAnchor::BottomLeft:case UIAnchor::BottomCenter:case UIAnchor::BottomRight:y=viewport.y-height-offsetY;break;
        default:break;
    }
    return {x,y};
}

void UIContext::beginFrame(Vec2 mousePosition,bool leftMouseDown) {
    if(!externalViewport_&&(renderer.framebuffer.width!=viewportWidth_||renderer.framebuffer.height!=viewportHeight_)){
        viewportWidth_=std::max(1,renderer.framebuffer.width);viewportHeight_=std::max(1,renderer.framebuffer.height);
        inputWidth_=viewportWidth_;inputHeight_=viewportHeight_;updateScale();
    }
    currentMouse={mousePosition.x*viewportWidth_/static_cast<float>(inputWidth_)/scale_,
                  mousePosition.y*viewportHeight_/static_cast<float>(inputHeight_)/scale_};
    currentMouseDown=leftMouseDown;
    mousePressedThisFrame=leftMouseDown&&!previousMouseDown;
    previousMouseDown=leftMouseDown;
    if(!leftMouseDown)activeSlider=nullptr;
}

void UIContext::panel(int x,int y,int width,int height,const std::string& title) {
    if(width<=0||height<=0)return;
    const int px=pixel(static_cast<float>(x)),py=pixel(static_cast<float>(y));
    const int pw=std::max(1,pixel(static_cast<float>(width))),ph=std::max(1,pixel(static_cast<float>(height)));
    const int border=std::max(1,pixel(1));
    renderer.rect(px,py,pw,ph,{24,30,43,245});
    renderer.line(px,py,px+pw-1,py,{73,86,108,255},border);
    renderer.line(px,py+ph-1,px+pw-1,py+ph-1,{73,86,108,255},border);
    renderer.line(px,py,px,py+ph-1,{73,86,108,255},border);
    renderer.line(px+pw-1,py,px+pw-1,py+ph-1,{73,86,108,255},border);
    if(!title.empty()) {
        const int inset=std::max(1,pixel(1)),titleHeight=std::max(1,pixel(20));
        renderer.rect(px+inset,py+inset,std::max(1,pw-2*inset),titleHeight,{36,46,64,255});
        renderer.text(pixel(static_cast<float>(x+8)),pixel(static_cast<float>(y+7)),title,{210,226,250,255},fontScale(1));
    }
}

void UIContext::label(int x,int y,const std::string& value,Color color,int scale) {
    renderer.text(pixel(static_cast<float>(x)),pixel(static_cast<float>(y)),value,color,fontScale(scale));
}

bool UIContext::button(int x,int y,int w,int h,const std::string& label,Vec2 mouse,bool mousePressed,bool& wasPressed) {
    const Vec2 logicalMouse{mouse.x*viewportWidth_/static_cast<float>(inputWidth_)/scale_,
                            mouse.y*viewportHeight_/static_cast<float>(inputHeight_)/scale_};
    const bool inside=logicalMouse.x>=x&&logicalMouse.x<x+w&&logicalMouse.y>=y&&logicalMouse.y<y+h;
    const int px=pixel(static_cast<float>(x)),py=pixel(static_cast<float>(y));
    const int pw=std::max(1,pixel(static_cast<float>(w))),ph=std::max(1,pixel(static_cast<float>(h)));
    renderer.rect(px,py,pw,ph,inside?Color{68,92,130,255}:Color{42,52,70,255});
    renderer.text(pixel(static_cast<float>(x+6)),pixel(static_cast<float>(y+5)),label,{255,255,255,255},fontScale(1));
    const bool clicked=inside&&mousePressed&&!wasPressed;wasPressed=mousePressed;return clicked;
}

bool UIContext::button(int x,int y,int width,int height,const std::string& textValue) {
    const bool inside=currentMouse.x>=x&&currentMouse.x<x+width&&currentMouse.y>=y&&currentMouse.y<y+height;
    const Color fill=currentMouseDown&&inside?Color{68,102,148,255}:
                     inside?Color{58,78,110,255}:Color{42,52,70,255};
    const int px=pixel(static_cast<float>(x)),py=pixel(static_cast<float>(y));
    const int pw=std::max(1,pixel(static_cast<float>(width))),ph=std::max(1,pixel(static_cast<float>(height)));
    renderer.rect(px,py,pw,ph,fill);
    renderer.line(px,py,px+pw-1,py,{91,112,143,255},std::max(1,pixel(1)));
    renderer.line(px,py+ph-1,px+pw-1,py+ph-1,{20,27,39,255},std::max(1,pixel(1)));
    const int textWidth=static_cast<int>(textValue.size())*4-1;
    renderer.text(pixel(static_cast<float>(x+std::max(5,(width-textWidth)/2))),
                  pixel(static_cast<float>(y+std::max(2,(height-5)/2))),
                  textValue,{242,246,255,255},fontScale(1));
    return inside&&mousePressedThisFrame;
}

bool UIContext::checkbox(int x,int y,const std::string& textValue,bool& value) {
    constexpr int size=12;
    const int hitWidth=size+7+static_cast<int>(textValue.size())*4;
    const bool inside=currentMouse.x>=x&&currentMouse.x<x+hitWidth&&currentMouse.y>=y&&currentMouse.y<y+size+4;
    const int px=pixel(static_cast<float>(x)),py=pixel(static_cast<float>(y)),box=std::max(1,pixel(static_cast<float>(size)));
    renderer.rect(px,py,box,box,{14,19,29,255});
    renderer.line(px,py,px+box-1,py,{95,111,137,255},std::max(1,pixel(1)));
    renderer.line(px,py+box-1,px+box-1,py+box-1,{95,111,137,255},std::max(1,pixel(1)));
    if(value) {
        const int inset=std::max(1,pixel(3));
        renderer.rect(px+inset,py+inset,std::max(1,box-2*inset),std::max(1,box-2*inset),{112,190,255,255});
        renderer.line(pixel(static_cast<float>(x+2)),pixel(static_cast<float>(y+6)),pixel(static_cast<float>(x+5)),pixel(static_cast<float>(y+9)),{220,240,255,255},std::max(1,pixel(2)));
        renderer.line(pixel(static_cast<float>(x+5)),pixel(static_cast<float>(y+9)),pixel(static_cast<float>(x+10)),pixel(static_cast<float>(y+2)),{220,240,255,255},std::max(1,pixel(2)));
    }
    renderer.text(pixel(static_cast<float>(x+size+7)),pixel(static_cast<float>(y+3)),textValue,{220,230,245,255},fontScale(1));
    if(inside&&mousePressedThisFrame)value=!value;
    return inside&&mousePressedThisFrame;
}

bool UIContext::slider(int x,int y,int width,float& value,float minimum,float maximum) {
    if(width<12||!std::isfinite(minimum)||!std::isfinite(maximum)||maximum<=minimum)
        throw std::invalid_argument("invalid UI slider range");
    const int left=x+5,right=x+width-5;
    const int trackWidth=std::max(1,right-left);
    const bool inside=currentMouse.x>=x&&currentMouse.x<x+width&&currentMouse.y>=y-5&&currentMouse.y<y+12;
    if(mousePressedThisFrame&&inside&&!activeSlider)activeSlider=&value;
    const bool dragging=activeSlider==&value;
    if(dragging&&currentMouseDown) {
        const float amount=aether::clamp((currentMouse.x-left)/static_cast<float>(trackWidth),0.0f,1.0f);
        value=minimum+(maximum-minimum)*amount;
    }
    value=aether::clamp(value,minimum,maximum);
    const float amount=(value-minimum)/(maximum-minimum);
    const int knobX=left+static_cast<int>(std::lround(amount*trackWidth));
    renderer.rect(pixel(static_cast<float>(left)),pixel(static_cast<float>(y+4)),std::max(1,pixel(static_cast<float>(trackWidth))),std::max(1,pixel(4)),{13,18,27,255});
    renderer.rect(pixel(static_cast<float>(left)),pixel(static_cast<float>(y+4)),std::max(0,pixel(amount*trackWidth)),std::max(1,pixel(4)),{62,139,203,255});
    renderer.circle(pixel(static_cast<float>(knobX)),pixel(static_cast<float>(y+6)),std::max(1,pixel(5)),dragging||(inside&&!activeSlider)?Color{186,222,255,255}:Color{140,183,224,255});
    return inside&&mousePressedThisFrame;
}

void UIContext::progressBar(int x,int y,int width,int height,float progress) {
    if(width<=0||height<=0)return;
    progress=aether::clamp(progress,0.0f,1.0f);
    const int px=pixel(static_cast<float>(x)),py=pixel(static_cast<float>(y));
    const int pw=std::max(1,pixel(static_cast<float>(width))),ph=std::max(1,pixel(static_cast<float>(height)));
    renderer.rect(px,py,pw,ph,{14,19,29,255});
    renderer.rect(px+std::max(1,pixel(1)),py+std::max(1,pixel(1)),std::max(0,pixel(static_cast<float>(width-2)*progress)),std::max(0,ph-2*std::max(1,pixel(1))),{72,154,215,255});
    renderer.line(px,py,px+pw-1,py,{77,94,120,255},std::max(1,pixel(1)));
    renderer.line(px,py+ph-1,px+pw-1,py+ph-1,{77,94,120,255},std::max(1,pixel(1)));
}

} // namespace aethergl