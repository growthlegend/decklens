#pragma once
#include "search.hpp"
#include <span>

namespace dl {
inline constexpr uint64_t gibibyte=uint64_t{1}<<30;
inline constexpr uint64_t defaultReserve=reserveGiB*gibibyte;
struct LowSpace : Error {using Error::Error;};

// Historical battle entries can be older than a later roster or profile.
enum class Source { Import, Battle, Ranking, Roster, Profile };
struct SeenPlayer {
    string name,tag,clan,clanTag;
    int64_t seen=0;
    Source source=Source::Roster;
};
struct StoreConfig {
    fs::path file;
    uint64_t reserve=defaultReserve;
    std::function<uint64_t(const fs::path&)> available{};
};
struct StoreStats {
    int64_t players=0,clans=0;
    uint64_t bytes=0,free=0,reserve=0;
};
enum class Refresh {Clan, Player};
fs::path databasePath();
StoreConfig storeConfig(const Options&);
void databaseCommand(const Options&);
SeenPlayer readPlayer(const Json&,Source,int64_t stamp=0);

class PlayerStore {
    struct Impl;
    std::unique_ptr<Impl> db;
public:
    static constexpr size_t batchSize=128;
    static constexpr int deckTTL=180;
    explicit PlayerStore(StoreConfig config);
    ~PlayerStore();
    PlayerStore(const PlayerStore&)=delete;
    PlayerStore& operator=(const PlayerStore&)=delete;
    // Each batch is atomic. A disk reserve violation rolls it back.
    void write(std::span<const SeenPlayer>);
    void checkSpace()const;
    StoreStats stats()const;
    bool empty()const;
    optional<string> due(Refresh,int64_t before)const;
    void refreshed(Refresh,const string& id,int64_t stamp);
    bool countriesStale(int64_t before)const;
    void listCountries(const set<int64_t>&,int64_t stamp);
    optional<int64_t> dueCountry(int64_t before)const;
    void refreshedCountry(int64_t country,int64_t stamp);
    vector<SeenPlayer> find(const string& name,const optional<string>& clan={},int limit=20)const;
    // Never use a local hit as proof of the opponent's identity.
    optional<SeenPlayer> hint(const Query&)const;
    vector<Clan> shortClans(const string& label)const;
    void cacheDeck(const string& id,const string& filter,const History&,int64_t fetched);
    optional<CachedDeck> deck(const string& id,const string& filter,int64_t current)const;
};
}
