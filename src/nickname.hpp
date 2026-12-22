#pragma once
#include "multilingual.hpp"
namespace dl {
// Fixed convolutional decoder for player and clan labels. A model is just
// a Unicode alphabet and numeric weights, never an executable graph.
class NicknameNet {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit NicknameNet(const fs::path&,const fs::path& cjk={});
    static std::shared_ptr<const NicknameNet> loadOptional(const fs::path& file);
    ~NicknameNet();
    Hit read(const Crop&,int pass=0)const;
};
}
