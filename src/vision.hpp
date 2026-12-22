#pragma once
#include "badge.hpp"
#include "multilingual.hpp"
namespace dl {
Image topBand(const Image&);
class Vision {
    std::unique_ptr<Recognizer> clock,nick,clan;
    std::string folder;
    Json examples;
    string sampleName,sampleClan;
    bool sampleReplay=false,teaching=false,forceSolo=false,allowSolo=false;
public:
    string language,reason;
    Badges badges;
    vector<int> badgeRanks;
    bool labelsSeen=false,useBadges=true;
    explicit Vision(const Options&);
    ~Vision();
    optional<Reading> read(const Image&,int pass=0,optional<Layout> boxes={},bool quick=false);
    void learn(const Image&,string name,string group,optional<Layout> boxes);
};
}
