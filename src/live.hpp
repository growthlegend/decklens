#pragma once
#include "search.hpp"
namespace dl {
class PlayerCatalog;
class BadgeVotes;
struct LiveResult {
    Player player;
    History h;
    int checked=0,total=0;
    bool partial=false;
    string source{};
    int cacheAge=-1;
};
// One match only. The caller resets it on success, gap, scene change or timeout.
struct LiveRetry {
    string key,source;
    int checked=0,total=0;
    bool partial=false;
    vector<Player> players;
    // A changed clan may only be supplied after two high-confidence frames.
    std::function<optional<Query>()> refresh{};
    // The local player's completed matches remain relevant even if the
    // current roster (or the OCR reading of the clan) changes.
    struct Journal {string owner;Json data;};
    optional<Journal> journal;
    bool journalOnly=false;
    set<string> verifiedHints;
};
// An empty clan search is evidence about the reading, not a terminal API
// failure. Only fresh OCR evidence may start another network pass.
struct NeedLabels : Miss {using Miss::Miss;};
class LiveAttempts {
    set<vector<string>> tried;
    set<vector<string>> checkedEvidence;
    vector<string> lastNames;
public:
    LiveRetry retry;
    string reason;
    bool admit(const Query&);
    optional<Query> select(optional<Query>,const Tracker&,const BadgeVotes&,const Reading&,const Options&);
};
using PublishLive=std::function<void(const LiveResult&)>;
using TimedFetch=std::function<string(const string&,double)>;
LiveResult lookupLive(const Options&,const Query&,const vector<int>& badgeRanks,
                      double deadline,const TimedFetch&,const BatchFetch& batch={},
                      const PublishLive& preview={},LiveRetry* retry=nullptr,PlayerCatalog* catalog=nullptr);
}
