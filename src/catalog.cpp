#include "catalog.hpp"
#include <ctime>
#include <iterator>

namespace dl {
namespace {
int64_t battleTime(const string& s){
    // Public logs use UTC, e.g. 20261220T104001.000Z. Never promote an
    // undated historical name or membership to a current observation.
    if(s.size()!=20||s[8]!='T'||s[15]!='.'||s[19]!='Z')return 0;
    std::tm parsed{};
    if(strptime(s.c_str(),"%Y%m%dT%H%M%S",&parsed)!=s.data()+15)return 0;
    auto stamp=timegm(&parsed);
    if(stamp<=0||stamp>std::time(nullptr)+300)return 0;
    char roundtrip[24]{};
    if(!strftime(roundtrip,sizeof(roundtrip),"%Y%m%dT%H%M%S",&parsed)||s.compare(0,15,roundtrip))return 0;
    return stamp;
}
void appendPlayer(vector<SeenPlayer>& out,const Json& item,Source source,int64_t stamp){
    try{out.push_back(readPlayer(item,source,stamp));}
    catch(const Error&){ /* Optional records in logs/rankings may omit a tag. */ }
}
}

vector<SeenPlayer> rosterPlayers(const Clan& group,const Json& members){
    vector<SeenPlayer> out;
    auto stamp=std::time(nullptr);
    for(size_t i=0;i<members.size();++i){
        auto row=members.at(i);
        auto name=clean(row["name"].text());
        if(name.empty()||name.size()>400||group.name.empty()||group.name.size()>400)continue;
        out.push_back({name,tag(row["tag"].text()),group.name,group.tag,stamp,Source::Roster});
    }
    return out;
}
vector<SeenPlayer> rankedPlayers(const Json& items){
    vector<SeenPlayer> out;
    auto stamp=std::time(nullptr);
    for(size_t i=0;i<items.size();++i)appendPlayer(out,items.at(i),Source::Ranking,stamp);
    return out;
}
vector<SeenPlayer> battlePlayers(const Json& log){
    vector<SeenPlayer> out;
    for(size_t i=0;i<log.size();++i){
        auto row=log.at(i);
        auto stamp=battleTime(row["battleTime"].text());
        if(!stamp)continue;
        for(auto field:{"team","opponent"}){
            auto side=row[field];
            for(size_t j=0;j<side.size();++j)appendPlayer(out,side.at(j),Source::Battle,stamp);
        }
    }
    return out;
}
void PlayerCatalog::warn(const Error& e){
    if(!warned)cerr<<"Локальная база — "<<e.what()<<" Поиск продолжится через API.\n";
    warned=true;
}
optional<SeenPlayer> PlayerCatalog::hint(const Query& q){
    try{return store.hint(q);}
    catch(const Error& e){warn(e);return {};}
}
vector<SeenPlayer> PlayerCatalog::candidates(const vector<string>& names){
    vector<SeenPlayer> out;
    try{
        for(auto& name:names){
            // The name is indexed. Never infer uniqueness from a truncated list.
            auto matches=store.find(name,{},65);
            if(matches.size()==65)return {};
            out.insert(out.end(),matches.begin(),matches.end());
        }
    }catch(const Error& e){warn(e);return {};}
    return out;
}
vector<Clan> PlayerCatalog::shortClans(const string& label){
    try{return store.shortClans(label);}
    catch(const Error& e){warn(e);return {};}
}
optional<CachedDeck> PlayerCatalog::deck(const string& id,const string& mode){
    try{return store.deck(id,mode,std::time(nullptr));}
    catch(const Error& e){warn(e);return {};}
}
void PlayerCatalog::remember(const string& id,const string& mode,const History& h){
    summary=Summary{id,mode,h,std::time(nullptr)};
}
void PlayerCatalog::observe(vector<SeenPlayer> rows){
    // Keep callbacks to libcurl free of disk writes. Limit the memory retained
    // if a large or malformed response arrives in the middle of a search.
    constexpr size_t limit=32768;
    if(rows.size()>limit-pending.size())rows.resize(limit-pending.size());
    pending.insert(pending.end(),std::make_move_iterator(rows.begin()),std::make_move_iterator(rows.end()));
}
void PlayerCatalog::flush(){
    if(pending.empty()&&!summary)return;
    try{
        std::span<const SeenPlayer> rows(pending);
        while(!rows.empty()&&!stop){
            auto n=min(rows.size(),PlayerStore::batchSize);
            store.write(rows.first(n));
            rows=rows.subspan(n);
        }
        if(summary&&!stop)store.cacheDeck(summary->id,summary->mode,summary->h,summary->stamp);
        warned=false;
    }catch(const Error& e){warn(e);}
    pending.clear();
    summary.reset();
}
}
