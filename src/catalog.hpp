#pragma once
#include "store.hpp"

namespace dl {
// Extract only the keys needed for future lookups, never store full API responses.
vector<SeenPlayer> rosterPlayers(const Clan&,const Json& members);
vector<SeenPlayer> rankedPlayers(const Json& items);
vector<SeenPlayer> battlePlayers(const Json& log);

class PlayerCatalog {
    struct Summary {string id,mode;History h;int64_t stamp;};
    PlayerStore& store;
    vector<SeenPlayer> pending;
    optional<Summary> summary;
    bool warned=false;
    void warn(const Error&);
public:
    explicit PlayerCatalog(PlayerStore& store):store(store){}
    optional<SeenPlayer> hint(const Query&);
    vector<SeenPlayer> candidates(const vector<string>& names);
    vector<Clan> shortClans(const string&);
    optional<CachedDeck> deck(const string&,const string&);
    void remember(const string&,const string&,const History&);
    void observe(vector<SeenPlayer> rows);
    void flush();
};
}
