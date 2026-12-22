#pragma once
#include "multilingual.hpp"
namespace dl {
// Fill missing glyphs only when the line has a plausible fixed pitch.
class CjkGlyphs {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit CjkGlyphs(const fs::path& file);
    ~CjkGlyphs();
    optional<Hit> complete(const Crop&,std::u32string text,const vector<float>& centers,int confidence)const;
};
}
