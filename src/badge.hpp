#pragma once
#include "media.hpp"
namespace dl {
// Quantized, contrast-normalized luminance plus a coarse colour map.
// Only descriptors from generic templates can be exported.
class Badges {
    static constexpr int count=13*13, colors=7*7*3;
    using Patch = std::array<int16_t,count+colors>;
    vector<pair<int,Patch>> refs;
    static bool sample(const Image&,int,int,int,int,Patch&);
public:
    size_t loadLocal();
    size_t build(const fs::path& manifest,const fs::path& dir);
    void add(int id,const Image& img);
    vector<int> rank(const Image& hud,int cx,int cy,int width)const;
    bool empty()const{return refs.empty();}
};
class BadgeVotes {
    std::deque<vector<int>> recent;
    string key;
    double last=0;
public:
    void reset(){recent.clear();key.clear();last=0;}
    void add(const string& clan,const vector<int>& ids,double stamp);
    vector<int> best(const string& clan)const;
    int confirmed(const string& clan)const;
};
}
