#pragma once
#include "search.hpp"
#include "matcher.hpp"
#include <unordered_map>
namespace dl {
struct Snapshot {
    int64_t fetched=0;
    string key;
    int clanCount=0;
    vector<Player> players;
    vector<NameKey> features;
    std::unordered_map<string,vector<size_t>> byName;
    std::unordered_map<string,int> visualCount;
    void build();
    optional<Player> exact(const string& name)const;
};
class FastIndex {
    fs::path directory;
    std::function<int64_t()> seconds;
    std::mutex lock;
    std::unordered_map<string,std::shared_ptr<const Snapshot>> groups;
    fs::path groupFile(const string& key)const;
    fs::path deckFile(const string& tag,const string& mode)const;
    std::shared_ptr<const Snapshot> readGroup(const fs::path& path)const;
public:
    static constexpr int rosterTTL=6*3600, deckTTL=15*60;
    explicit FastIndex(fs::path dir={},std::function<int64_t()> timeSource={});
    size_t preload();
    std::shared_ptr<const Snapshot> get(const string& label);
    std::shared_ptr<const Snapshot> publish(const string& label,int clanCount,vector<Player> players);
    optional<CachedDeck> deck(const string& id,const string& mode)const;
    void storeDeck(const string& id,const string& mode,const History& h);
};
// The early pair has no fuzzy-match evidence. Both lookups still verify tags.
class PairGate {
    optional<Reading> previous;
    double when=-1;
public:
    void reset(){previous.reset();}
    bool add(const Reading& r,double stamp);
    optional<Query> select(const Reading&,double stamp,optional<Query> tracked,bool allowEarly=true);
};
}
