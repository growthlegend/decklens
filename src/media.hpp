#pragma once
#include "core.hpp"
namespace dl {
struct Image {
    int w=0,h=0;
    vector<uint8_t> rgb;
    double received=0;
    const uint8_t* pixel(int x,int y)const{return rgb.data()+3*(w*y+x);}
    uint8_t* pixel(int x,int y){return rgb.data()+3*(w*y+x);}
};
using FrameTap=std::function<optional<Image>()>;
string localIP(string input);
Image still(const fs::path&);
void frames(Options,const std::function<bool(const Image&)>&,const std::function<void()>& onGap={},
            const std::function<double()>& checkDeadline={},FrameTap* takeNewest=nullptr);
optional<Layout> layout();
Layout selectBoxes(const Image&);
void saveLayout(const Layout&);
}
