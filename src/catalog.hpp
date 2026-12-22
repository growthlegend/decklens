#pragma once
#include "store.hpp"

namespace dl {
// Extract only the keys needed for future lookups, never store full API responses.
vector<SeenPlayer> rosterPlayers(const Clan&,const Json& members);
vector<SeenPlayer> rankedPlayers(const Json& items);
vector<SeenPlayer> battlePlayers(const Json& log);

class PlayerCatalog {
    PlayerStore& store;
    vector<SeenPlayer> pending;
    bool warned=false;
    void warn(const Error&);
public:
    explicit PlayerCatalog(PlayerStore& store):store(store){}
    optional<SeenPlayer> hint(const Query&);
    void observe(vector<SeenPlayer> rows);
    void flush();
};
}
