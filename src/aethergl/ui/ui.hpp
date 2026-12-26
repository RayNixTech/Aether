#pragma once

#include <aethergl/renderer.hpp>

#include <string>

namespace aethergl {
enum class UIAnchor {
    TopLeft,TopCenter,TopRight,
    CenterLeft,Center,CenterRight,
    BottomLeft,BottomCenter,BottomRight
};

struct UIContext {
    explicit UIContext(Renderer& renderer_);
    Renderer& renderer;
    void beginFrame(Vec2 mousePosition, bool leftMouseDown);
    // Render dimensions are framebuffer pixels; logical dimensions match the mouse coordinate space.
    void setViewport(int renderWidth,int renderHeight,int logicalWidth=0,int logicalHeight=0);
    void setDesignSize(int width,int height);
    void setScale(float scale);
    float scale()const{return scale_;}
    Vec2 logicalViewportSize()const;
    Vec2 anchoredPosition(float offsetX,float offsetY,float width,float height,UIAnchor anchor=UIAnchor::TopLeft)const;
    void panel(int x, int y, int width, int height, const std::string& title={});
    void label(int x, int y, const std::string& value, Color color={220,230,245,255}, int scale=1);
    bool button(int x, int y, int width, int height, const std::string& text);
    bool checkbox(int x, int y, const std::string& text, bool& value);
    bool slider(int x, int y, int width, float& value, float minimum, float maximum);
    void progressBar(int x, int y, int width, int height, float progress);
    bool button(int x, int y, int width, int height, const std::string& label,
                Vec2 mouse, bool mousePressed, bool& wasPressed);
private:
    Vec2 currentMouse{};
    bool currentMouseDown=false;
    bool previousMouseDown=false;
    bool mousePressedThisFrame=false;
    const float* activeSlider=nullptr; // value of the slider being dragged
    int viewportWidth_=1,viewportHeight_=1,inputWidth_=1,inputHeight_=1,designWidth_=1,designHeight_=1;
    float userScale_=1,scale_=1;
    bool externalViewport_=false,designSizeSet_=false;
    void updateScale();
    int pixel(float value)const;
    int fontScale(int value)const;
};


} // namespace aethergl