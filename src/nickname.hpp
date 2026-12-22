#pragma once
#include "multilingual.hpp"
namespace dl {
// Fixed convolutional decoder for the nickname line only. A model is just
// a Unicode alphabet and numeric weights, never an executable graph.
class NicknameNet {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit NicknameNet(const fs::path&,const fs::path& cjk={});
    ~NicknameNet();
    Hit read(const Crop&)const;
};
}
