#include "renderer.hpp"
#include "renderer_detail.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>

namespace aethergl {
using namespace detail;
void Renderer::rect(int x,int y,int w,int h,Color c) {
    ensureActive();
    if(w<=0||h<=0)return;
    const int left=std::max(0,x),top=std::max(0,y),right=std::min(framebuffer.width,x+w),bottom=std::min(framebuffer.height,y+h);
    const Vec4 linear=c.toFloat();
    const long long scissorRight=pipeline.scissorTest?static_cast<long long>(pipeline.scissor.x)+pipeline.scissor.width:framebuffer.width;
    const long long scissorBottom=pipeline.scissorTest?static_cast<long long>(pipeline.scissor.y)+pipeline.scissor.height:framebuffer.height;
    const int clipLeft=static_cast<int>(std::clamp<long long>(pipeline.scissorTest?pipeline.scissor.x:0,0,framebuffer.width));
    const int clipTop=static_cast<int>(std::clamp<long long>(pipeline.scissorTest?pipeline.scissor.y:0,0,framebuffer.height));
    const int clipRight=static_cast<int>(std::clamp<long long>(scissorRight,0,framebuffer.width));
    const int clipBottom=static_cast<int>(std::clamp<long long>(scissorBottom,0,framebuffer.height));
    for(int py=std::max(top,clipTop);py<std::min(bottom,clipBottom);++py) {
        for(int px=std::max(left,clipLeft);px<std::min(right,clipRight);++px) {
            const auto index=static_cast<std::size_t>(py)*static_cast<std::size_t>(framebuffer.width)+
                             static_cast<std::size_t>(px);
            storePixel(framebuffer,index,linear);
        }
    }
}
void Renderer::line(int x0,int y0,int x1,int y1,Color c,int thickness) {
    ensureActive();
    const int dx=std::abs(x1-x0),sx=x0<x1?1:-1,dy=-std::abs(y1-y0),sy=y0<y1?1:-1;
    int error=dx+dy;
    for(;;) { rect(x0-thickness/2,y0-thickness/2,thickness,thickness,c); if(x0==x1&&y0==y1)break;
        const int twice=2*error;if(twice>=dy){error+=dy;x0+=sx;}if(twice<=dx){error+=dx;y0+=sy;} }
}
void Renderer::circle(int cx,int cy,int radius,Color c,int) {
    ensureActive();
    if(radius<0)return;
    const long long radiusSquared=static_cast<long long>(radius)*radius;
    const int firstY=static_cast<int>(std::max<long long>(-static_cast<long long>(radius),-static_cast<long long>(cy)));
    const int lastY=static_cast<int>(std::min<long long>(radius,static_cast<long long>(framebuffer.height)-1-cy));
    for(int offsetY=firstY;offsetY<=lastY;++offsetY) {
        const auto remaining=radiusSquared-static_cast<long long>(offsetY)*offsetY;
        const int halfWidth=static_cast<int>(std::sqrt(static_cast<double>(remaining)));
        const long long left=static_cast<long long>(cx)-halfWidth;
        const long long right=static_cast<long long>(cx)+halfWidth+1;
        rect(static_cast<int>(std::clamp<long long>(left,std::numeric_limits<int>::min(),std::numeric_limits<int>::max())),
             cy+offsetY,static_cast<int>(std::min<long long>(right-left,std::numeric_limits<int>::max())),1,c);
    }
}
void Renderer::drawTexture(const Texture& texture,int x,int y,int width,int height,Vec4 tint) {
    ensureActive();
    if(width<=0||height<=0)return;
    texture.validate();
    if(!std::isfinite(tint.x)||!std::isfinite(tint.y)||!std::isfinite(tint.z)||
       !std::isfinite(tint.w)||tint.w<0||tint.w>1)
        throw std::invalid_argument("invalid texture tint");
    for(int py=std::max(0,y);py<std::min(framebuffer.height,y+height);++py)
        for(int px=std::max(0,x);px<std::min(framebuffer.width,x+width);++px){
            const Vec2 uv{static_cast<float>(px-x)/width,static_cast<float>(py-y)/height};
            const Vec4 texel=texture.sample(uv).toFloat();
            const Vec4 color{texel.x*tint.x,texel.y*tint.y,texel.z*tint.z,texel.w*tint.w};
            const auto index=static_cast<std::size_t>(py)*static_cast<std::size_t>(framebuffer.width)+
                             static_cast<std::size_t>(px);
            storePixel(framebuffer,index,alphaOver(loadPixel(framebuffer,index),color));
        }
}
void Renderer::text(int x,int y,const std::string& value,Color color,int scale) {
    ensureActive();
    // Compact deterministic 3x5 glyphs for digits and common UI characters.
    static const std::map<char,std::array<const char*,5>> glyphs{
        {'0',{"111","101","101","101","111"}},{'1',{"010","110","010","010","111"}},
        {'2',{"111","001","111","100","111"}},{'3',{"111","001","111","001","111"}},
        {'4',{"101","101","111","001","001"}},{'5',{"111","100","111","001","111"}},
        {'6',{"111","100","111","101","111"}},{'7',{"111","001","010","010","010"}},
        {'8',{"111","101","111","101","111"}},{'9',{"111","101","111","001","111"}},
        {'A',{"010","101","111","101","101"}},{'B',{"110","101","110","101","110"}},
        {'C',{"011","100","100","100","011"}},{'D',{"110","101","101","101","110"}},
        {'E',{"111","100","110","100","111"}},{'F',{"111","100","110","100","100"}},
        {'G',{"011","100","101","101","011"}},{'H',{"101","101","111","101","101"}},
        {'I',{"111","010","010","010","111"}},{'J',{"001","001","001","101","111"}},
        {'K',{"101","101","110","101","101"}},{'L',{"100","100","100","100","111"}},
        {'M',{"101","111","111","101","101"}},{'N',{"101","111","111","111","101"}},
        {'O',{"111","101","101","101","111"}},{'P',{"110","101","110","100","100"}},
        {'Q',{"111","101","101","111","001"}},{'R',{"110","101","110","101","101"}},
        {'S',{"011","100","010","001","110"}},{'T',{"111","010","010","010","010"}},
        {'U',{"101","101","101","101","111"}},{'V',{"101","101","101","101","010"}},
        {'W',{"101","101","111","111","101"}},{'X',{"101","101","010","101","101"}},
        {'Y',{"101","101","010","010","010"}},{'Z',{"111","001","010","100","111"}},
        {' ',{"000","000","000","000","000"}},{':',{"000","010","000","010","000"}},
        {'-',{"000","000","111","000","000"}},{'.',{"000","000","000","000","010"}}
    };
    scale=std::max(1,scale); int cursor=x;
    for(char ch:value) { ch=static_cast<char>(std::toupper(static_cast<unsigned char>(ch))); auto it=glyphs.find(ch);
        if(it!=glyphs.end()) for(int row=0;row<5;++row) for(int col=0;col<3;++col)
            if(it->second[row][col]=='1') rect(cursor+col*scale,y+row*scale,scale,scale,color);
        cursor+=4*scale;
    }
}

} // namespace aethergl
