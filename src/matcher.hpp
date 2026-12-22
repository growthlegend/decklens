#pragma once
#include "core.hpp"
#include <unordered_map>
#include <numeric>
namespace dl {
// Unicode code points, never individual UTF-8 bytes.
using Glyphs=std::u32string;
inline int rowDistance(const Glyphs& a,const Glyphs& b){
    vector<int> d(b.size()+1);
    std::iota(d.begin(),d.end(),0);
    for(auto c:a){
        int diag=d[0]++;
        for(size_t j=0;j<b.size();++j){
            int old=d[j+1];
            d[j+1]=min({d[j]+1,old+1,diag+(c!=b[j])});
            diag=old;
        }
    }
    return d.back();
}
// Myers bit-vector global Levenshtein, one bit per character in the pattern.
// Build the masks once per OCR alternative, reuse for every roster entry.
class Myers {
    Glyphs pattern;
    std::array<uint64_t,128> ascii{};
    std::unordered_map<char32_t,uint64_t> other;
public:
    explicit Myers(const Glyphs& s):pattern(s){
        if(s.size()>64)return;
        for(size_t j=0;j<s.size();++j){
            auto c=s[j];
            (c<128?ascii[c]:other[c])|=uint64_t(1)<<j;
        }
    }
    int distance(const Glyphs& text)const{
        if(pattern.empty())return int(text.size());
        if(pattern.size()>64)return rowDistance(pattern,text);
        int score=int(pattern.size());
        uint64_t plus=~uint64_t(0),minus=0,top=uint64_t(1)<<(pattern.size()-1);
        for(char32_t c:text){
            uint64_t eq=0;
            if(c<128)eq=ascii[c];
            else if(auto i=other.find(c);i!=other.end())eq=i->second;
            uint64_t vertical=eq|minus;
            uint64_t horizontal=(((eq&plus)+plus)^plus)|eq;
            uint64_t ins=minus|~(horizontal|plus);
            uint64_t del=plus&horizontal;
            score+=int(bool(ins&top))-int(bool(del&top));
            ins=(ins<<1)|1;del<<=1;
            plus=del|~(vertical|ins);
            minus=ins&vertical;
        }
        return score;
    }
    double similarity(const Glyphs& s)const{
        size_t n=max(s.size(),pattern.size());
        return n?1.-double(distance(s))/n:0.;
    }
};
inline Glyphs collapsed(Glyphs s){
    s.erase(std::unique(s.begin(),s.end()),s.end());
    return s;
}
struct NameKey {
    Glyphs full,shorter;
    explicit NameKey(const string& s):full(chars(visual(s))),shorter(collapsed(full)){}
};
struct NamePattern {
    Myers full,shorter;
    explicit NamePattern(const Glyphs& s):full(s),shorter(collapsed(s)){}
    double similarity(const NameKey& s)const{
        auto value=full.similarity(s.full);
        return value>=.96?value:max(value,.96*shorter.similarity(s.shorter));
    }
};
}
