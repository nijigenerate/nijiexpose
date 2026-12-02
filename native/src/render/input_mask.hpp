#pragma once
#include <cstdint>
#include <cstddef>
#include <algorithm>
#include <map>
#include <utility>
#include <vector>
namespace nijiexpose::render {
struct InputRect {
    int x,y,w,h;
    bool operator==(const InputRect& other) const {
        return x==other.x && y==other.y && w==other.w && h==other.h;
    }
};
// Map framebuffer alpha to surface coordinates. Conservative coverage: a
// logical cell is interactive if any overlapping physical pixel has alpha >= 8.
// Vulkan rows are top-down; OpenGL rows are bottom-up.
inline std::vector<InputRect> inputRects(const unsigned char* rgba,int pw,int ph,
                                         int lw,int lh,bool bottomUp) {
    std::vector<InputRect> result;
    if(!rgba || pw<=0 || ph<=0 || lw<=0 || lh<=0)return result;
    const bool sameSize=pw==lw && ph==lh;
    const auto stride=std::size_t(pw)*4;
    // Horizontal pixel spans are the same for every logical row.
    std::vector<std::pair<int,int>> columns;
    if(!sameSize) {
        columns.reserve(lw);
        for(int x=0;x<lw;++x) {
            columns.emplace_back(int(int64_t(x)*pw/lw),
                                 int((int64_t(x+1)*pw+lw-1)/lw));
        }
    }
    std::map<std::pair<int,int>,std::size_t> previous;
    for(int y=0;y<lh;++y) {
        const int y0=int(int64_t(y)*ph/lh);
        const int y1=int((int64_t(y+1)*ph+lh-1)/lh);
        const auto* firstRow=rgba+std::size_t(bottomUp?ph-1-y0:y0)*stride;
        std::map<std::pair<int,int>,std::size_t> current;
        auto covered=[&](int x) {
            if(sameSize)return firstRow[std::size_t(x)*4+3]>=8;
            const auto [x0,x1]=columns[x];
            for(int py=y0;py<y1;++py) {
                const auto row=std::size_t(bottomUp?ph-1-py:py)*stride;
                for(int px=x0;px<x1;++px)
                    if(rgba[row+std::size_t(px)*4+3]>=8)return true;
            }
            return false;
        };
        for(int x=0;x<lw;) {
            if(!covered(x)){++x;continue;}
            const int first=x++;
            while(x<lw && covered(x))++x;
            const auto key=std::make_pair(first,x-first);
            auto old=previous.find(key);
            if(old!=previous.end()) {
                ++result[old->second].h;
                current.emplace(key,old->second);
            } else {
                current.emplace(key,result.size());
                result.push_back({first,y,x-first,1});
            }
        }
        previous.swap(current);
    }
    return result;
}
}
