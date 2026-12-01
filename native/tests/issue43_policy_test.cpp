#include "render/scene_alpha.hpp"
#include "render/input_mask.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace nijiexpose::render;
void require(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
bool near(float a,float b){return std::abs(a-b)<1e-6f;}
int main(){
    try {
        for(float a:{0.f,.25f,.5f,1.f}) {
            const std::array<float,4> straight{.8f,.4f,.2f,a};
            const auto premul=premultipliedBackground(straight);
            for(int c=0;c<3;++c)require(near(premul[c],straight[c]*a),"Premultiplied clear");
            require(near(premul[3],a),"Scene alpha unchanged");
            const auto opaque=opaqueBackgroundComposite(premul,straight);
            for(int c=0;c<3;++c)require(near(opaque[c],straight[c]),"Opaque matte RGB");
            require(opaque[3]==1.f,"Opaque matte alpha");
        }
        const auto sample=opaqueBackgroundComposite({.5f,0,.25f,.5f},{0,1,0,0});
        require(near(sample[0],.5f) && near(sample[1],.5f) && near(sample[2],.25f),"Premultiplied scene over matte");
        require(!desktopBackgroundTransparency,"Desktop alpha is opt-in");
        // 1x, 1.25x, 1.5x, 2x: exact logical cell coverage; OpenGL and Vulkan row order.
        for(int physical:{8,10,12,16}) {
            constexpr int logical=8;
            std::vector<unsigned char> top(std::size_t(physical)*physical*4,0),bottom=top;
            auto put=[&](int x,int y,unsigned char a){top[(std::size_t(y)*physical+x)*4+3]=a;
                bottom[(std::size_t(physical-1-y)*physical+x)*4+3]=a;};
            for(int y=0;y<physical/2;++y)for(int x=0;x<physical/2;++x)put(x,y,255);
            put(physical-1,physical-1,7); // near-transparent remains click-through
            const auto expected=std::vector<InputRect>{{0,0,4,4}};
            require(inputRects(top.data(),physical,physical,logical,logical,false)==expected,"Top-down scaled region");
            require(inputRects(bottom.data(),physical,physical,logical,logical,true)==expected,"Bottom-up scaled region");
            put(physical-1,physical-1,8);
            require(inputRects(top.data(),physical,physical,logical,logical,false)==std::vector<InputRect>{{0,0,4,4},{7,7,1,1}},"Threshold edge");
        }
        // Uneven fractional scaling and non-square surfaces: compare coverage
        // against an independent per-pixel geometric-overlap oracle.
        for(const auto dims: {std::array<int,4>{13,7,9,5}, {17,19,11,12}, {5,4,8,7}}) {
            const int pw=dims[0],ph=dims[1],lw=dims[2],lh=dims[3];
            std::vector<unsigned char> data(std::size_t(pw)*ph*4,0);
            for(int y=0;y<ph;++y)for(int x=0;x<pw;++x)
                if((x*13+y*7)%11==0)data[(std::size_t(y)*pw+x)*4+3]=255;
            auto rects=inputRects(data.data(),pw,ph,lw,lh,false);
            for(int y=0;y<lh;++y)for(int x=0;x<lw;++x) {
                bool wanted=false;
                for(int py=0;py<ph;++py)for(int px=0;px<pw;++px)
                    if(data[(std::size_t(py)*pw+px)*4+3]>=8 &&
                       px*lw<(x+1)*pw && (px+1)*lw>x*pw &&
                       py*lh<(y+1)*ph && (py+1)*lh>y*ph)wanted=true;
                int actual=0;
                for(const auto& r:rects)if(x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h)++actual;
                require(actual==int(wanted),"Uneven fractional region coverage / overlap");
            }
        }
        std::vector<unsigned char> holes(4*4*4,0);
        for(int y=0;y<4;++y)for(int x=0;x<4;++x)if(x!=1)holes[(y*4+x)*4+3]=255;
        require(inputRects(holes.data(),4,4,4,4,false)==std::vector<InputRect>{{0,0,1,4},{2,0,2,4}},"Preserve holes and merge vertical runs");
        std::fill(holes.begin(),holes.end(),0);
        require(inputRects(holes.data(),4,4,4,4,false).empty(),"Empty mask");
        require(inputRects(nullptr,4,4,4,4,false).empty(),"Null input");
        std::cout<<"PASS: alpha/matte (4 values), source-over, 4 DPI ratios x 2 orientations, threshold, 3 uneven dimension cases, holes, empty and invalid mask\n";
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
