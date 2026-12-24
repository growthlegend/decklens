#pragma once
#include "core.hpp"
namespace dl {
class FastIndex;
struct Snapshot;
struct Clan {string name,tag;};
struct Player {string name,tag,clan;bool approximate=false;};
struct Form {
    int kind=0; // 0 base, 1 evolved, 2 hero, 3 unknown
    string image{};
    int64_t id=0;
};
Form formOf(const Json&);
string labelFor(const string&);
struct Encounter {
    Player opponent;
    string clanTag,time;
    vector<string> cards;vector<Form> forms{};
    string description()const;
};
struct Query {
    string name,clan;
    vector<string> names,alternatives;
    bool replay=false,manual=false;
    vector<pair<string,string>> pairs;
    // Nonzero only for a separate, tentative evidence check. Never pass
    // these short minority readings to a normal fuzzy roster search.
    int requiredBadge=0;
    // Two strong frames can agree before the normal three-frame vote.
    bool confirmedPair=false;
};
struct History {string mode,last;int count=0,total=0;vector<string> cards;vector<Form> forms{};
    string message(const string&)const;
};
struct CachedDeck {History h; int age=0;};
Json encodeHistory(const History&);
optional<History> decodeHistory(const Json&);
History summarize(const Json&,const string&,const string&);
bool validMode(const string&);
bool coherent(const Query&);
optional<Player> choose(const vector<Player>&,const Query&,const Snapshot* prepared=nullptr);
class Api {
    Options opts;
    FastIndex* index=nullptr;
    std::function<string(const string&)> fetch;
    std::mutex lock;
    map<string,pair<double,string>> cache;
    double nextRoster=0;
    Json get(const string&,bool cached=true);
    vector<Json> pages(const string&,int,bool* partial=nullptr);
    vector<Player> members(const Clan&);
    optional<Player> recent(const Query&);
public:
    Api(Options o,std::function<string(const string&)> f,FastIndex* idx=nullptr):
        opts(std::move(o)),index(idx),fetch(std::move(f)){}
    std::shared_ptr<const Snapshot> warm(const string& clan);
    vector<Clan> clans(const string&,const vector<string>& extra={});
    vector<Player> roster(const vector<Clan>&);
    vector<Encounter> encounters(const string& owner,const string& clan);
    Player resolve(const Query&);
    History report(const string& player);
};
class Tracker {
    std::deque<pair<double,Reading>> rows;
public:
    void clear(){rows.clear();}
    optional<Query> add(const Reading& r,double stamp,bool allowClanOnly=false);
    optional<Query> repeated(int badge)const;
};
}
