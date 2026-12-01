#pragma once
#include <array>
#include <algorithm>
namespace nijiexpose::render {
// UI/settings use straight RGBA; the scene render target uses premultiplied RGBA.
inline thread_local std::array<float,4> backgroundColor{0,0,0,0};
inline thread_local bool desktopBackgroundTransparency=false;
inline std::array<float,4> premultipliedBackground(std::array<float,4> c) {
    c[3]=std::clamp(c[3],0.f,1.f);
    for (int i=0;i<3;++i) c[i]*=c[3];
    return c;
}
inline std::array<float,4> opaqueBackgroundComposite(std::array<float,4> c,
                                                     const std::array<float,4>& matte) {
    for (int i=0;i<3;++i) c[i]+=matte[i]*(1.f-c[3]);
    c[3]=1.f;
    return c;
}
}
